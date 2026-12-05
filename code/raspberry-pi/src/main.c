/*
 * Gateway main program of the Raspberry Pi (see src/gateway/README.md).
 *
 * Deviations from the Design Document:
 * - Chapter 6, Section 6.1, Requirement 1.10: if the ESP32 BLE address, the
 *   pre-shared key or the Telegram credentials are missing or invalid in the
 *   configuration file, the gateway stops without a Telegram warning,
 *   because no warning can be sent without a valid bot token and chat id.
 *   The warning is sent for an invalid schedule.
 * - Chapter 3 (Raspberry Pi flowchart): the BLE connection is started
 *   before a valid time is available; only the transmission of the schedule
 *   and the time (STARTUP) waits for a valid time (Requirements 1.2 and
 *   1.4).
 */
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <openssl/crypto.h>

#include "alerts/alerts.h"
#include "ble/bluez_central.h"
#include "ble/message_dispatch.h"
#include "ble/startup_transfer.h"
#include "config/device_config.h"
#include "gateway/gateway_events.h"
#include "gateway/reminder_tracker.h"
#include "logging/logging.h"
#include "notifications/notifier.h"
#include "notifications/telegram.h"
#include "schedule/schedule.h"
#include "time_sync/ntp_clock.h"
#include "time_sync/time_service.h"

#define MAIN_LOG_MODULE "main"

/* Exit status for a wrong command line (as most command-line tools). */
#define MAIN_EXIT_USAGE 2

/*
 * Everything the gateway threads share. Kept in static storage: the
 * schedule and the notifier queue are too large for the stack, and the
 * callbacks of the BLE, time and notifier threads point into it.
 */
typedef struct
{
    device_config_t config;
    schedule_t schedule;
    startup_schedule_entry_t startup_entries[SCHEDULE_MAX_INTAKES];
    startup_daily_schedule_t startup_schedule;
    bool schedule_valid;
    time_service_t time_service;
    notifier_t notifier;
    gateway_events_t events;
    message_dispatch_t dispatch;
    ble_central_t *central;
    reminder_tracker_t reminders;
    char reminder_text[NOTIFIER_TEXT_CAPACITY];
} gateway_t;

static gateway_t gateway;

/* Set by the signal handler; read by the main loop (MISRA 21.5 record). */
static volatile sig_atomic_t main_stop_requested = 0;

/*
 * Signal handler for SIGTERM and SIGINT: only set the flag, nothing else
 * (async-signal-safe). Design Document, Chapter 6, Section 6.2,
 * Requirement 4.10 (the last valid time is saved by the shutdown in main()).
 */
static void main_on_signal(int signal_number)
{
    (void)signal_number;
    main_stop_requested = 1;
}

/*
 * Install the handler for SIGTERM (systemd) and SIGINT (Ctrl+C) and ignore
 * SIGPIPE, so a closed socket or pipe returns EPIPE instead of ending the
 * process. Returns 0 on success.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.10, and
 * Section 6.3, Requirement 5.4.
 */
static int main_install_signals(void)
{
    struct sigaction stop_action;
    struct sigaction ignore_action;
    int result = -1;

    (void)memset(&stop_action, 0, sizeof(stop_action));
    (void)memset(&ignore_action, 0, sizeof(ignore_action));
    stop_action.sa_handler = main_on_signal;
    ignore_action.sa_handler = SIG_IGN;
    if ((sigemptyset(&stop_action.sa_mask) == 0) &&
        (sigemptyset(&ignore_action.sa_mask) == 0) &&
        (sigaction(SIGTERM, &stop_action, NULL) == 0) &&
        (sigaction(SIGINT, &stop_action, NULL) == 0) &&
        (sigaction(SIGPIPE, &ignore_action, NULL) == 0))
    {
        result = 0;
    }

    return result;
}

/*
 * notifier send function: send one text via the Telegram Bot API with the
 * synchronised time (or the last valid time) for the certificate check.
 * Nonzero makes the notifier repeat the text later (Threat D3).
 * Design Document, Chapter 2, Section 2.1 (Telegram connection), and
 * Chapter 6, Section 6.2, Requirements 4.5 and 4.10.
 */
static int main_send_telegram(void *context, const char *text)
{
    gateway_t *state = context;
    int64_t certificate_time = 0;
    int result = -1;

    if (time_service_get_certificate_time(&state->time_service, &certificate_time) != 0)
    {
        log_warn(MAIN_LOG_MODULE, "No time for the certificate check: Telegram retried later");
    }
    else if (telegram_send_message(state->config.bot_token, state->config.chat_id, text,
                                   certificate_time) != TELEGRAM_RESULT_OK)
    {
        log_warn(MAIN_LOG_MODULE, "Telegram message not sent: retried later");
    }
    else
    {
        result = 0;
    }

    return result;
}

/*
 * Send today's schedule and the current time after the authenticated BLE
 * connection is established; without valid time nothing is sent.
 * Runs on the BLE thread. Design Document, Chapter 3 (Raspberry Pi
 * flowchart), and Chapter 6, Section 6.1, Requirements 1.2, 1.4, 1.5
 * and 3.2.
 */
static void main_send_startup(gateway_t *state)
{
    int64_t now = 0;

    if (!time_service_get_time(&state->time_service, &now))
    {
        log_warn(MAIN_LOG_MODULE, "Dispenser connected without valid time: nothing sent");
    }
    else if (ble_send_startup_data_at(now, &state->startup_schedule,
                                      ble_central_secure_send_payload, state->central) != 0)
    {
        log_error(MAIN_LOG_MODULE, "Schedule and time could not be sent");
    }
    else if (message_dispatch_set_entry_count(&state->dispatch,
                                              state->startup_schedule.entry_count) != 0)
    {
        log_error(MAIN_LOG_MODULE, "Schedule sent but not registered for reports");
    }
    else
    {
        log_info(MAIN_LOG_MODULE, "Schedule and time sent to the dispenser");
    }
}

/*
 * ble_central event callback: send the schedule on connection and log the
 * other events (the detail text is not logged, it may contain codes).
 * Design Document, Chapter 3 (Raspberry Pi flowchart), and Chapter 6,
 * Section 6.1, Requirements 3.1 and 3.2.
 */
static void main_on_ble_event(void *context, ble_central_event_t event, const char *detail)
{
    gateway_t *state = &gateway;

    (void)context;
    (void)detail;
    if (event == BLE_CENTRAL_EVENT_CONNECTED)
    {
        log_info(MAIN_LOG_MODULE, "Authenticated connection to the dispenser");
        main_send_startup(state);
    }
    else if (event == BLE_CENTRAL_EVENT_DISCONNECTED)
    {
        log_info(MAIN_LOG_MODULE, "Dispenser disconnected: reconnecting");
    }
    else
    {
        log_warn(MAIN_LOG_MODULE, "Bluetooth error: reconnecting");
    }
}

/*
 * ble_central heartbeat callback: its context is the dispatcher (the
 * shared callback_context of ble_central), so the events are taken from
 * the gateway state. Design Document, Chapter 6, Section 6.1,
 * Requirement 3.5.
 */
static int main_on_heartbeat_timeout(void *context)
{
    (void)context;
    return gateway_events_on_heartbeat_timeout(&gateway.events);
}

/*
 * Queue the Telegram reminder of every intake time that the local time has
 * passed since the last check; nothing without valid time.
 * Design Document, Chapter 3 (Raspberry Pi flowchart, "Intake time
 * reached?"), and Chapter 6, Section 6.1, Requirements 1.2 and 1.11.
 */
static void main_check_reminders(gateway_t *state)
{
    int64_t now = 0;

    if (!time_service_get_time(&state->time_service, &now))
    {
        reminder_tracker_reset(&state->reminders);
    }
    else
    {
        size_t intake_index = 0U;
        size_t checked = 0U;

        while ((checked <= state->schedule.intake_count) &&
               reminder_tracker_next_due(&state->reminders, &state->schedule, now,
                                         &intake_index))
        {
            checked++;
            if ((schedule_format_reminder(&state->schedule, intake_index, state->reminder_text,
                                          sizeof(state->reminder_text)) == SCHEDULE_RESULT_OK) &&
                (notifier_post(&state->notifier, state->reminder_text) == 0))
            {
                log_info(MAIN_LOG_MODULE, "Intake reminder queued for Telegram");
            }
            else
            {
                log_error(MAIN_LOG_MODULE, "Intake reminder could not be queued");
            }
            (void)memset(state->reminder_text, 0, sizeof(state->reminder_text));
        }
    }
}

/*
 * Load the schedule of the configuration file and prepare the STARTUP
 * entries. On an error the "invalid configuration" warning is queued and
 * no schedule will be sent (operation stays stopped).
 * Design Document, Chapter 6, Section 6.1, Requirements 1.9 and 1.10.
 */
static void main_load_schedule(gateway_t *state, const char *config_path)
{
    state->schedule_valid =
        (schedule_load(config_path, &state->schedule) == SCHEDULE_RESULT_OK) &&
        (schedule_build_startup(&state->schedule, state->startup_entries, SCHEDULE_MAX_INTAKES,
                                &state->startup_schedule) == SCHEDULE_RESULT_OK);
    if (!state->schedule_valid)
    {
        log_error(MAIN_LOG_MODULE, "Schedule invalid: no schedule is sent to the dispenser");
        (void)gateway_events_post_alert(&state->events, ALERT_INVALID_CONFIG);
    }
}

/*
 * Create and start the BLE central for the configured ESP32 with the
 * dispatcher and the event callbacks. Returns 0 on success.
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication), and
 * Chapter 6, Section 6.1, Requirements 3.1-3.5.
 */
static int main_start_ble(gateway_t *state)
{
    ble_central_config_t ble_config;
    message_dispatch_callbacks_t callbacks;
    int result = -1;

    (void)memset(&ble_config, 0, sizeof(ble_config));
    callbacks.on_result = gateway_events_on_result;
    callbacks.on_report_unassigned = gateway_events_on_unassigned;
    callbacks.on_fault = gateway_events_on_fault;
    callbacks.on_day_end = gateway_events_on_day_end;
    callbacks.context = &state->events;
    (void)memcpy(ble_config.device_address, state->config.ble_address,
                 sizeof(ble_config.device_address));
    (void)memcpy(ble_config.psk, state->config.psk, sizeof(ble_config.psk));
    ble_config.adapter_path = NULL;
    ble_config.on_event = main_on_ble_event;
    ble_config.on_message = message_dispatch_on_message;
    ble_config.on_heartbeat_timeout = main_on_heartbeat_timeout;
    /* One context for all callbacks: the dispatcher needs it. */
    ble_config.callback_context = &state->dispatch;

    if (message_dispatch_init(&state->dispatch, &callbacks) == 0)
    {
        state->central = ble_central_create(&ble_config);
        if ((state->central != NULL) && (ble_central_start(state->central) == 0))
        {
            result = 0;
        }
    }
    /* OPENSSL_cleanse() cannot be removed by the compiler as a dead store. */
    OPENSSL_cleanse(ble_config.psk, sizeof(ble_config.psk));

    return result;
}

/*
 * Prepare the notifier (Telegram thread) and the time service (time
 * thread) and start both. Returns 0 on success.
 * Design Document, Chapter 2, Section 2.1 (intake schedule and time
 * control, Telegram connection), and Chapter 6, Section 6.1,
 * Requirements 1.1-1.3, and Section 6.2, Requirement 4.10.
 */
static int main_start_services(gateway_t *state, const char *last_time_path)
{
    notifier_config_t notifier_config;
    time_sync_ops_t time_ops;
    int result = -1;

    notifier_config.send = main_send_telegram;
    notifier_config.context = state;
    notifier_config.first_retry_ms = NOTIFIER_FIRST_RETRY_MS;
    notifier_config.max_retry_ms = NOTIFIER_MAX_RETRY_MS;
    time_ops.request_sync = ntp_clock_request_sync;
    time_ops.read_synchronized_time = ntp_clock_read_synchronized_time;
    time_ops.send_unavailable_alert = gateway_events_on_time_unavailable;
    time_ops.context = &state->events;
    state->events.notifier = &state->notifier;

    if ((notifier_init(&state->notifier, &notifier_config) == 0) &&
        (time_service_init(&state->time_service, &time_ops, last_time_path) == 0) &&
        (notifier_start(&state->notifier) == 0) &&
        (time_service_start(&state->time_service) == 0))
    {
        result = 0;
    }

    return result;
}

/*
 * Stop all threads in the order BLE, time, Telegram (the first two post
 * into the notifier), save the last valid time (time_service_stop) and
 * wipe the secrets. Design Document, Chapter 6, Section 6.2,
 * Requirement 4.10, and Section 6.3, Requirement 5.3.
 */
static void main_shutdown(gateway_t *state)
{
    if (state->central != NULL)
    {
        ble_central_stop(state->central);
        ble_central_destroy(state->central);
        state->central = NULL;
    }
    time_service_stop(&state->time_service);
    notifier_stop(&state->notifier);
    time_service_destroy(&state->time_service);
    notifier_destroy(&state->notifier);
    device_config_clear(&state->config);
    log_info(MAIN_LOG_MODULE, "Gateway stopped");
}

/*
 * Start the gateway: logging, configuration (argument one), time thread
 * with the last valid time file (argument two), Telegram thread and, with
 * a valid schedule, the BLE connection to the ESP32. Then check the
 * reminders once per second until SIGTERM or SIGINT, and shut down.
 * Design Document, Chapter 2, Section 2.1 (System start and logging),
 * Chapter 3 (Raspberry Pi flowchart), and Chapter 6, Section 6.1,
 * Requirements 1.1-1.11 and 3.1-3.5, Section 6.2, Requirements 4.6 and
 * 4.10, and Section 6.3, Requirements 5.3 and 5.4.
 */
int main(int argc, char *argv[])
{
    const struct timespec one_second = {1, 0};
    int status = EXIT_SUCCESS;

    /* log_init() prints the start-up message; failure is not fatal. */
    (void)log_init(NULL);

    if ((argc != 3) || (argv[1] == NULL) || (argv[2] == NULL))
    {
        log_error(MAIN_LOG_MODULE,
                  "Usage: medication_dispenser_gateway CONFIG_FILE LAST_TIME_FILE");
        status = MAIN_EXIT_USAGE;
    }
    else if (main_install_signals() != 0)
    {
        log_error(MAIN_LOG_MODULE, "Signal handlers could not be installed");
        status = EXIT_FAILURE;
    }
    else if (device_config_load(argv[1], &gateway.config) != DEVICE_CONFIG_OK)
    {
        /* Without bot token no Telegram alert is possible. */
        log_error(MAIN_LOG_MODULE, "Device configuration invalid: gateway not started");
        status = EXIT_FAILURE;
    }
    else if (main_start_services(&gateway, argv[2]) != 0)
    {
        log_error(MAIN_LOG_MODULE, "Time or Telegram thread could not be started");
        main_shutdown(&gateway);
        status = EXIT_FAILURE;
    }
    else
    {
        main_load_schedule(&gateway, argv[1]);
        if (gateway.schedule_valid && (main_start_ble(&gateway) != 0))
        {
            log_error(MAIN_LOG_MODULE, "Bluetooth could not be started");
            (void)gateway_events_post_alert(&gateway.events, ALERT_DEVICE_UNREACHABLE);
        }
        log_info(MAIN_LOG_MODULE, "Gateway running");

        while (main_stop_requested == 0)
        {
            if (gateway.schedule_valid)
            {
                main_check_reminders(&gateway);
            }
            /* An interrupted sleep only shortens this pass. */
            (void)nanosleep(&one_second, NULL);
        }
        main_shutdown(&gateway);
    }

    log_shutdown();
    return status;
}
