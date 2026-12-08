/*
 * Loopback integration test (task 28): the gateway (Raspberry Pi) and the
 * ESP32 logic exchange real protected messages over an in-memory link.
 *
 * Real code on the gateway side: schedule (configuration parsing, target
 * weights), startup_transfer (STARTUP payload), secure_channel.c (OpenSSL,
 * client), heartbeat_monitor, message_dispatch and alerts.
 * Real code on the ESP32 side: secure_channel_mbedtls.c (mbedTLS, server,
 * functions renamed to esp32_secure_channel_* by CMake as in the interop
 * test), startup_session, link_supervisor with heartbeat_client,
 * report_buffer, dose_monitor with dosing and day_end, and wall_clock.
 *
 * Replaced by test code: BlueZ (bluez_central.c), NimBLE
 * (ble_secure_transport.c) and the radio. The link carries whole protected
 * messages, so the BLE fragmentation and the GATT/MTU handling are not
 * covered. The small glue of bluez_central.c (ble_dispatch_message()),
 * main.c (STARTUP after the connected event), app_ble.c, dose_task.c and
 * day_end_sequence.c is repeated below in a few lines each. The day end is
 * tested up to the boundary of the deep sleep: all reports sent
 * (day_end_flush_status() is DONE), heartbeat stopped on both sides; the
 * LED hold and esp_deep_sleep_start() need the hardware.
 *
 * Both sides use one simulated monotonic millisecond time; the gateway's
 * Unix time is LOOPBACK_START_UNIX plus that time.
 *
 * Design Document, Chapter 2, Section 2.1 (Bluetooth communication, dose
 * evaluation, intake schedule), Chapter 3 (flowcharts), and Chapter 6,
 * Requirements 1.4-1.7, 1.10, 2.9-2.13, 3.2-3.5 and 4.1-4.3.
 */

#include "../../protocol/include/report_message.h"
#include "../../protocol/include/secure_channel.h"
#include "../../protocol/include/startup_message.h"
#include "../src/alerts/alerts.h"
#include "../src/ble/heartbeat_monitor.h"
#include "../src/ble/message_dispatch.h"
#include "../src/ble/startup_transfer.h"
#include "../src/schedule/schedule.h"

#include "day_end.h"
#include "dose_monitor.h"
#include "esp_random.h"
#include "link_supervisor.h"
#include "report_buffer.h"
#include "startup_session.h"
#include "wall_clock.h"

#include <limits.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Renamed ESP32 backend functions (same signatures as secure_channel.h). */
int esp32_secure_channel_init(secure_channel_t *channel, secure_channel_role_t role,
                              const uint8_t psk[SECURE_CHANNEL_PSK_SIZE]);
int esp32_secure_channel_process_handshake(secure_channel_t *channel, const uint8_t *input,
                                           size_t input_size, uint8_t *output,
                                           size_t output_capacity, size_t *output_size,
                                           bool *established);
int esp32_secure_channel_seal(secure_channel_t *channel,
                              secure_channel_message_type_t message_type,
                              const uint8_t *plaintext, size_t plaintext_size, uint8_t *output,
                              size_t output_capacity, size_t *output_size);
int esp32_secure_channel_open(secure_channel_t *channel, const uint8_t *input, size_t input_size,
                              secure_channel_message_type_t *message_type, uint8_t *plaintext,
                              size_t plaintext_capacity, size_t *plaintext_size);
void esp32_secure_channel_clear(secure_channel_t *channel);

#define CHECK(condition)                                                    \
    do                                                                      \
    {                                                                       \
        if (!(condition))                                                   \
        {                                                                   \
            (void)fprintf(stderr, "loopback check failed at line %d: %s\n", \
                          __LINE__, #condition);                            \
            return 1;                                                       \
        }                                                                   \
    } while (0)

/* 2026-12-08 05:00:00 UTC = 06:00 Austrian local time (CET). */
#define LOOPBACK_START_UNIX INT64_C(1796706000)
#define SECONDS(s) ((uint64_t)(s) * UINT64_C(1000))
#define MINUTES(m) (SECONDS(m) * UINT64_C(60))
#define HOURS(h) (MINUTES(h) * UINT64_C(60))
/* Monotonic time of a local time on the test day (start is 06:00). */
#define AT(h, m) (HOURS((h) - 6) + MINUTES(m))

#define LINK_QUEUE_SIZE 16U
#define LINK_FRAME_SIZE (SECURE_CHANNEL_OVERHEAD + 256U)
#define MAX_EVENTS 64U

/* Schedule of the nursing staff: 07:00 one tablet A, 12:00 two tablets A. */
static const char loopback_config[] =
    "{\"medications\": [{\"id\": \"a\", \"name\": \"Medikament A\", \"tablet_weight_g\": 0.1}],"
    "\"intakes\": [{\"time\": \"07:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 1}]},"
    "{\"time\": \"12:00\", \"medications\": [{\"id\": \"a\", \"quantity\": 2}]}]}";

static const uint8_t loopback_psk[SECURE_CHANNEL_PSK_SIZE] = {
    0x3AU, 0x91U, 0x5CU, 0x07U, 0xE2U, 0x4DU, 0xB8U, 0x16U, 0x6FU, 0xA3U, 0x28U,
    0xD4U, 0x0BU, 0x7EU, 0xC5U, 0x92U, 0x41U, 0xFAU, 0x1DU, 0x88U, 0x63U, 0xBEU,
    0x05U, 0x9CU, 0xE7U, 0x32U, 0x4AU, 0xD1U, 0x76U, 0x0FU, 0xB9U, 0x24U};

/* One direction of the radio link: whole protected messages in order. */
typedef struct
{
    uint8_t frames[LINK_QUEUE_SIZE][LINK_FRAME_SIZE];
    size_t sizes[LINK_QUEUE_SIZE];
    size_t head;
    size_t count;
} link_queue_t;

/* An event the gateway passed on (dispatcher callback). */
typedef struct
{
    char kind; /* 'R' result, 'U' unassigned, 'F' fault, 'D' day end */
    report_status_t status;
    uint8_t detail;
    alert_t alert;
} gateway_event_t;

typedef struct
{
    secure_channel_t channel;
    heartbeat_monitor_t monitor;
    message_dispatch_t dispatch;
    schedule_t schedule;
    startup_schedule_entry_t entries[SCHEDULE_MAX_INTAKES];
    startup_daily_schedule_t startup;
    gateway_event_t events[MAX_EVENTS];
    size_t event_count;
    uint32_t heartbeats;
    uint32_t unreachable_alerts;
    uint32_t reconnect_attempts;
    bool session_failed;
} gateway_side_t;

typedef struct
{
    secure_channel_t channel;
    startup_session_t session;
    link_supervisor_t link;
    report_buffer_t reports;
    dose_monitor_t monitor;
    wall_clock_t clock;
    uint32_t table_day;
    bool table_registered;
    uint32_t heartbeats_sent;
    uint32_t disconnect_requests;
    bool day_end_done;
    bool session_failed;
} esp32_side_t;

typedef struct
{
    uint64_t now_ms;
    bool connected;
    link_queue_t to_esp32;
    link_queue_t to_gateway;
    gateway_side_t gateway;
    esp32_side_t esp32;
    /* A protected frame of the first session, for the replay check. */
    uint8_t old_frame[LINK_FRAME_SIZE];
    size_t old_frame_size;
} loopback_t;

static loopback_t lb;

/*
 * Host replacement for the ESP32 hardware RNG used by the mbedTLS backend.
 * Design Document, Chapter 6, Section 6.2, Requirements 4.1 and 4.9.
 */
void esp_fill_random(void *buf, size_t len)
{
    if ((len > (size_t)INT_MAX) || (RAND_bytes((unsigned char *)buf, (int)len) != 1))
    {
        (void)memset(buf, 0, len);
    }
}

/* Put one frame on a link direction; returns false if the link is full. */
static bool link_push(link_queue_t *queue, const uint8_t *frame, size_t size)
{
    size_t slot;

    if ((queue->count >= LINK_QUEUE_SIZE) || (size > LINK_FRAME_SIZE))
    {
        return false;
    }
    slot = (queue->head + queue->count) % LINK_QUEUE_SIZE;
    (void)memcpy(queue->frames[slot], frame, size);
    queue->sizes[slot] = size;
    queue->count++;
    return true;
}

/* Take the oldest frame of a link direction; returns false if empty. */
static bool link_pop(link_queue_t *queue, uint8_t *frame, size_t *size)
{
    if (queue->count == 0U)
    {
        return false;
    }
    (void)memcpy(frame, queue->frames[queue->head], queue->sizes[queue->head]);
    *size = queue->sizes[queue->head];
    queue->head = (queue->head + 1U) % LINK_QUEUE_SIZE;
    queue->count--;
    return true;
}

/* ---- Gateway side ------------------------------------------------------ */

/* Record a dispatcher event and the Telegram warning it maps to. */
static void gateway_record(char kind, report_status_t status, uint8_t detail, alert_t alert)
{
    if (lb.gateway.event_count < MAX_EVENTS)
    {
        gateway_event_t *event = &lb.gateway.events[lb.gateway.event_count];

        event->kind = kind;
        event->status = status;
        event->detail = detail;
        event->alert = alert;
        lb.gateway.event_count++;
    }
}

static void gateway_on_result(void *context, report_status_t status, uint8_t intake_index)
{
    (void)context;
    gateway_record('R', status, intake_index, alert_from_result(status));
}

static void gateway_on_unassigned(void *context, report_status_t status)
{
    (void)context;
    gateway_record('U', status, REPORT_MESSAGE_NO_INTAKE, alert_from_result(status));
}

static void gateway_on_fault(void *context, report_status_t status,
                             report_fault_state_t fault_state)
{
    (void)context;
    gateway_record('F', status, (uint8_t)fault_state, alert_from_fault(status, fault_state));
}

static void gateway_on_day_end(void *context)
{
    (void)context;
    gateway_record('D', REPORT_STATUS_TAKEN, 0U, ALERT_NONE);
}

/* Seal one gateway message and put it on the link (ble_secure_send()). */
static int gateway_send(secure_channel_message_type_t type, const uint8_t *payload, size_t size)
{
    uint8_t frame[LINK_FRAME_SIZE];
    size_t frame_size = 0U;

    if (!lb.connected ||
        (secure_channel_seal(&lb.gateway.channel, type, payload, size, frame, sizeof(frame),
                             &frame_size) != 0) ||
        !link_push(&lb.to_esp32, frame, frame_size))
    {
        return -1;
    }
    return 0;
}

/* secure_send_payload_fn of startup_transfer. */
static int gateway_send_startup(void *context, const uint8_t *payload, size_t payload_size)
{
    (void)context;
    return gateway_send(SECURE_CHANNEL_MESSAGE_STARTUP, payload, payload_size);
}

/* heartbeat_acknowledge_fn: empty ACKNOWLEDGEMENT. */
static int gateway_acknowledge(void *context)
{
    (void)context;
    lb.gateway.heartbeats++;
    return gateway_send(SECURE_CHANNEL_MESSAGE_ACKNOWLEDGEMENT, NULL, 0U);
}

static int gateway_alert(void *context)
{
    (void)context;
    lb.gateway.unreachable_alerts++;
    return 0;
}

static int gateway_reconnect(void *context)
{
    (void)context;
    lb.gateway.reconnect_attempts++;
    return 0;
}

/* Glue of bluez_central.c, ble_dispatch_message(). */
static int gateway_dispatch(secure_channel_message_type_t type, const uint8_t *payload,
                            size_t size)
{
    if (type == SECURE_CHANNEL_MESSAGE_HEARTBEAT)
    {
        return ((size == 0U) && (heartbeat_monitor_on_heartbeat(&lb.gateway.monitor, lb.now_ms,
                                                                 gateway_acknowledge,
                                                                 NULL) == 0))
                   ? 0
                   : -1;
    }
    if ((type == SECURE_CHANNEL_MESSAGE_STARTUP) ||
        (type == SECURE_CHANNEL_MESSAGE_ACKNOWLEDGEMENT))
    {
        return -1;
    }
    if ((type == SECURE_CHANNEL_MESSAGE_DAY_END) &&
        ((size != 0U) || (heartbeat_monitor_on_day_end(&lb.gateway.monitor) != 0)))
    {
        return -1;
    }
    return message_dispatch_on_message(&lb.gateway.dispatch, type, payload, size);
}

/* Glue of main.c: schedule and time after the connected event. */
static int gateway_on_connected(void)
{
    int64_t now_unix = LOOPBACK_START_UNIX + (int64_t)(lb.now_ms / UINT64_C(1000));

    if ((heartbeat_monitor_on_connected(&lb.gateway.monitor, lb.now_ms) != 0) ||
        (ble_send_startup_data_at(now_unix, &lb.gateway.startup, gateway_send_startup, NULL) !=
         0) ||
        (message_dispatch_set_entry_count(&lb.gateway.dispatch, lb.gateway.startup.entry_count) !=
         0))
    {
        return -1;
    }
    return 0;
}

/* ---- ESP32 side -------------------------------------------------------- */

/* report_buffer_send_fn: seal and send one report (app_ble_send_report()). */
static bool esp32_send_report(void *context, uint8_t message_type, const uint8_t *payload,
                              size_t length)
{
    uint8_t frame[LINK_FRAME_SIZE];
    size_t frame_size = 0U;
    secure_channel_message_type_t type = (secure_channel_message_type_t)message_type;

    (void)context;
    if (!lb.connected ||
        (esp32_secure_channel_seal(&lb.esp32.channel, type, payload, length, frame,
                                   sizeof(frame), &frame_size) != 0) ||
        !link_push(&lb.to_gateway, frame, frame_size))
    {
        return false;
    }
    if (type == SECURE_CHANNEL_MESSAGE_DAY_END)
    {
        link_supervisor_on_day_end_sent(&lb.esp32.link);
    }
    return true;
}

/* link_supervisor_send_fn: empty HEARTBEAT (app_ble_send_heartbeat()). */
static int esp32_send_heartbeat(void *context)
{
    uint8_t frame[LINK_FRAME_SIZE];
    size_t frame_size = 0U;

    (void)context;
    if (!lb.connected ||
        (esp32_secure_channel_seal(&lb.esp32.channel, SECURE_CHANNEL_MESSAGE_HEARTBEAT, NULL, 0U,
                                   frame, sizeof(frame), &frame_size) != 0) ||
        !link_push(&lb.to_gateway, frame, frame_size))
    {
        return -1;
    }
    lb.esp32.heartbeats_sent++;
    return 0;
}

/* Send the buffered reports while connected (app_ble_flush_reports()). */
static void esp32_flush(void)
{
    if (lb.connected)
    {
        (void)report_buffer_flush(&lb.esp32.reports, esp32_send_report, NULL);
    }
}

/* Carry out startup_session actions (app_ble_apply()). */
static void esp32_apply_session(const startup_session_actions_t *actions)
{
    if (actions->set_time)
    {
        (void)wall_clock_set_unix_time(&lb.esp32.clock, actions->unix_seconds, lb.now_ms);
    }
    if (actions->report_no_time_active)
    {
        (void)report_buffer_push_fault(&lb.esp32.reports, REPORT_STATUS_NO_TIME,
                                       REPORT_FAULT_ACTIVE);
    }
    if (actions->report_no_time_cleared)
    {
        (void)report_buffer_push_fault(&lb.esp32.reports, REPORT_STATUS_NO_TIME,
                                       REPORT_FAULT_CLEARED);
    }
    if (actions->disconnect)
    {
        lb.esp32.disconnect_requests++;
    }
}

/* Handle one authenticated message (app_ble_on_message(), handle_event()). */
static int esp32_on_message(secure_channel_message_type_t type, const uint8_t *payload,
                            size_t size)
{
    startup_session_actions_t actions;

    if (type == SECURE_CHANNEL_MESSAGE_ACKNOWLEDGEMENT)
    {
        return ((size == 0U) && (link_supervisor_on_acknowledgement(&lb.esp32.link,
                                                                    lb.now_ms) == 0))
                   ? 0
                   : -1;
    }
    if (type != SECURE_CHANNEL_MESSAGE_STARTUP)
    {
        return -1;
    }
    switch (startup_session_on_startup(&lb.esp32.session, payload, size, &actions))
    {
        case STARTUP_SESSION_SCHEDULE_ACCEPTED:
        {
            startup_schedule_entry_t entries[DOSING_MAX_INTAKES];
            startup_daily_schedule_t schedule = {entries, 0U};

            /* dose_task_take_schedule(). */
            if (!startup_session_get_schedule(&lb.esp32.session, entries, DOSING_MAX_INTAKES,
                                              &schedule.entry_count) ||
                !dose_monitor_set_schedule(&lb.esp32.monitor, &schedule))
            {
                return -1;
            }
            link_supervisor_on_startup_valid(&lb.esp32.link, lb.now_ms);
            break;
        }
        case STARTUP_SESSION_TIME_UPDATED:
            link_supervisor_on_startup_valid(&lb.esp32.link, lb.now_ms);
            break;
        default:
            break;
    }
    esp32_apply_session(&actions);
    return 0;
}

/* One stable weight (dose_task_process(), dose_task_apply()). */
static void esp32_weigh(int32_t weight_milligrams)
{
    dose_monitor_actions_t actions;
    dose_monitor_clock_t clock = {WALL_CLOCK_ROW_NO_TABLE, 0U};
    const dosing_row_t *row = NULL;
    wall_clock_time_t now;

    if (lb.esp32.table_registered)
    {
        clock.row_status = wall_clock_current_row(&lb.esp32.clock, dose_monitor_table(&lb.esp32.monitor),
                                                  lb.esp32.table_day, lb.now_ms, &row);
        if ((clock.row_status == WALL_CLOCK_ROW_FOUND) &&
            wall_clock_now(&lb.esp32.clock, lb.now_ms, &now))
        {
            clock.seconds_since_local_midnight = now.seconds_since_local_midnight;
        }
    }
    dose_monitor_on_weight(&lb.esp32.monitor, lb.now_ms, weight_milligrams, &clock, &actions);
    if (actions.filling_error_changed)
    {
        (void)report_buffer_push_fault(&lb.esp32.reports, REPORT_STATUS_FILLING_ERROR,
                                       actions.filling_error_active ? REPORT_FAULT_ACTIVE
                                                                    : REPORT_FAULT_CLEARED);
    }
    if (actions.register_table && wall_clock_now(&lb.esp32.clock, lb.now_ms, &now))
    {
        /* wall_clock_service_set_table(). */
        lb.esp32.table_day = now.local_day;
        lb.esp32.table_registered = true;
    }
    if (actions.report_result)
    {
        (void)report_buffer_push_result(&lb.esp32.reports, actions.result_status,
                                        actions.intake_index);
    }
    if (actions.day_ended)
    {
        /* day_end_sequence_run() up to the wait for the reports. */
        if (actions.day_end_outcome.missed_dose)
        {
            (void)report_buffer_push_result(&lb.esp32.reports, REPORT_STATUS_MISSED,
                                            actions.day_end_outcome.last_intake_index);
        }
        (void)report_buffer_push_day_end(&lb.esp32.reports);
        lb.esp32.day_end_done = true;
    }
    /* The BLE thread sends new reports at its next tick. */
}

/* ---- Link and time ----------------------------------------------------- */

/* Deliver every queued frame in both directions until both are empty. */
static void deliver(void)
{
    uint8_t frame[LINK_FRAME_SIZE];
    uint8_t plaintext[LINK_FRAME_SIZE];
    size_t frame_size = 0U;
    size_t plaintext_size = 0U;
    secure_channel_message_type_t type;
    bool moved = true;

    while (moved)
    {
        moved = false;
        while (link_pop(&lb.to_esp32, frame, &frame_size))
        {
            moved = true;
            if ((esp32_secure_channel_open(&lb.esp32.channel, frame, frame_size, &type, plaintext,
                                           sizeof(plaintext), &plaintext_size) != 0) ||
                (esp32_on_message(type, plaintext, plaintext_size) != 0))
            {
                lb.esp32.session_failed = true;
            }
        }
        while (link_pop(&lb.to_gateway, frame, &frame_size))
        {
            moved = true;
            if (lb.old_frame_size == 0U)
            {
                (void)memcpy(lb.old_frame, frame, frame_size);
                lb.old_frame_size = frame_size;
            }
            if ((secure_channel_open(&lb.gateway.channel, frame, frame_size, &type, plaintext,
                                     sizeof(plaintext), &plaintext_size) != 0) ||
                (gateway_dispatch(type, plaintext, plaintext_size) != 0))
            {
                lb.gateway.session_failed = true;
            }
        }
    }
}

/* One second of both programs: BLE threads, monitors, then the link. */
static void tick(void)
{
    link_supervisor_actions_t link_actions;
    startup_session_actions_t session_actions;

    startup_session_tick(&lb.esp32.session, lb.now_ms, &session_actions);
    esp32_apply_session(&session_actions);
    link_supervisor_tick(&lb.esp32.link, lb.now_ms, report_buffer_count(&lb.esp32.reports),
                         esp32_send_heartbeat, NULL, &link_actions);
    if (link_actions.flush_reports)
    {
        esp32_flush();
    }
    if (link_actions.disconnect)
    {
        lb.esp32.disconnect_requests++;
    }
    (void)heartbeat_monitor_tick(&lb.gateway.monitor, lb.now_ms, gateway_alert,
                                 gateway_reconnect, NULL);
    deliver();
}

/* Advance the simulated time to target_ms in steps of one second. */
static void run_until(uint64_t target_ms)
{
    while (lb.now_ms < target_ms)
    {
        lb.now_ms += SECONDS(1);
        tick();
    }
}

/*
 * Establish a new authenticated connection: fresh sessions on both sides,
 * the three-message ECDHE/PSK handshake, then the connected events
 * (Requirements 1.4, 4.1, 4.9).
 */
static int connect_link(void)
{
    uint8_t client_hello[SECURE_CHANNEL_CLIENT_HELLO_SIZE];
    uint8_t server_hello[SECURE_CHANNEL_SERVER_HELLO_SIZE];
    uint8_t client_finish[SECURE_CHANNEL_CLIENT_FINISH_SIZE];
    size_t client_hello_size = 0U;
    size_t server_hello_size = 0U;
    size_t client_finish_size = 0U;
    size_t unused = 0U;
    bool gateway_established = false;
    bool esp32_established = false;

    CHECK(secure_channel_init(&lb.gateway.channel, SECURE_CHANNEL_ROLE_CLIENT, loopback_psk) == 0);
    CHECK(esp32_secure_channel_init(&lb.esp32.channel, SECURE_CHANNEL_ROLE_SERVER, loopback_psk) ==
          0);
    CHECK(secure_channel_start(&lb.gateway.channel, client_hello, sizeof(client_hello),
                               &client_hello_size) == 0);
    CHECK(esp32_secure_channel_process_handshake(&lb.esp32.channel, client_hello,
                                                 client_hello_size, server_hello,
                                                 sizeof(server_hello), &server_hello_size,
                                                 &esp32_established) == 0);
    CHECK(secure_channel_process_handshake(&lb.gateway.channel, server_hello, server_hello_size,
                                           client_finish, sizeof(client_finish),
                                           &client_finish_size, &gateway_established) == 0);
    CHECK(esp32_secure_channel_process_handshake(&lb.esp32.channel, client_finish,
                                                 client_finish_size, NULL, 0U, &unused,
                                                 &esp32_established) == 0);
    CHECK(gateway_established && esp32_established);
    lb.connected = true;

    /* ESP32 connected event (app_ble_handle_event()). */
    startup_session_on_connected(&lb.esp32.session, lb.now_ms);
    link_supervisor_on_authenticated(&lb.esp32.link);
    esp32_flush();
    /* Gateway connected event: STARTUP with schedule and time. */
    CHECK(gateway_on_connected() == 0);
    deliver();
    return 0;
}

/* The link breaks (BLE stack reports a disconnection on both sides). */
static void disconnect_link(void)
{
    link_supervisor_actions_t link_actions;

    lb.connected = false;
    lb.to_esp32.count = 0U;
    lb.to_gateway.count = 0U;
    startup_session_on_disconnected(&lb.esp32.session);
    link_supervisor_on_disconnected(&lb.esp32.link, lb.now_ms, &link_actions);
    (void)heartbeat_monitor_on_disconnected(&lb.gateway.monitor);
    secure_channel_clear(&lb.gateway.channel);
    esp32_secure_channel_clear(&lb.esp32.channel);
}

/* Return nonzero unless event number index has the expected content. */
static int expect_event(size_t index, char kind, report_status_t status, uint8_t detail,
                        alert_t alert)
{
    const gateway_event_t *event = &lb.gateway.events[index];

    if ((index >= lb.gateway.event_count) || (event->kind != kind) ||
        (event->status != status) || (event->detail != detail) || (event->alert != alert))
    {
        (void)fprintf(stderr, "  event %u: kind %c status %d detail %u alert %d\n",
                      (unsigned int)index, (index < lb.gateway.event_count) ? event->kind : '-',
                      (int)event->status, (unsigned int)event->detail, (int)event->alert);
        return 1;
    }
    return 0;
}

/* Start both programs: gateway schedule and monitors, ESP32 state. */
static int start_programs(void)
{
    static const message_dispatch_callbacks_t callbacks = {
        gateway_on_result, gateway_on_unassigned, gateway_on_fault, gateway_on_day_end, NULL};

    (void)memset(&lb, 0, sizeof(lb));
    /* Gateway: configuration and target weights (Requirements 1.9, 1.10). */
    CHECK(schedule_parse(loopback_config, strlen(loopback_config), &lb.gateway.schedule) ==
          SCHEDULE_RESULT_OK);
    CHECK(schedule_build_startup(&lb.gateway.schedule, lb.gateway.entries, SCHEDULE_MAX_INTAKES,
                                 &lb.gateway.startup) == SCHEDULE_RESULT_OK);
    CHECK(message_dispatch_init(&lb.gateway.dispatch, &callbacks) == 0);
    heartbeat_monitor_init(&lb.gateway.monitor);
    CHECK(heartbeat_monitor_start(&lb.gateway.monitor, lb.now_ms) == 0);
    /* ESP32 after reset: no schedule, no time. */
    startup_session_init(&lb.esp32.session, lb.now_ms);
    link_supervisor_init(&lb.esp32.link);
    report_buffer_init(&lb.esp32.reports);
    dose_monitor_init(&lb.esp32.monitor);
    wall_clock_init(&lb.esp32.clock);
    return 0;
}

/*
 * A whole day through both programs: handshake and STARTUP, filling check,
 * heartbeats, results with warnings, connection loss with buffered results
 * and reconnect, replay of an old frame, day end up to the deep sleep.
 */
static int test_day_over_loopback(void)
{
    uint8_t plaintext[LINK_FRAME_SIZE];
    size_t plaintext_size = 0U;
    secure_channel_message_type_t type;
    uint32_t heartbeats_before;
    size_t events_before;

    CHECK(start_programs() == 0);

    /* Connection and STARTUP at 06:00 (Requirements 1.4, 1.5, 3.1). */
    CHECK(connect_link() == 0);
    CHECK(startup_session_has_schedule(&lb.esp32.session));
    CHECK(lb.esp32.clock.valid && (lb.esp32.clock.unix_seconds_at_set == LOOPBACK_START_UNIX));
    CHECK(dose_monitor_state(&lb.esp32.monitor) == DOSE_MONITOR_FILLING_CHECK);
    CHECK(dose_monitor_table(&lb.esp32.monitor)->total_milligrams == 300);
    CHECK(link_supervisor_heartbeat_running(&lb.esp32.link));

    /* Filling check (Requirements 2.9, 2.10): wrong, then correct. */
    run_until(MINUTES(1));
    esp32_weigh(200);
    run_until(MINUTES(1) + SECONDS(10));
    esp32_weigh(300);
    run_until(MINUTES(2));
    CHECK(lb.esp32.table_registered);
    CHECK(dose_monitor_state(&lb.esp32.monitor) == DOSE_MONITOR_EVALUATING);
    CHECK(lb.gateway.event_count == 2U);
    CHECK(expect_event(0U, 'F', REPORT_STATUS_FILLING_ERROR, REPORT_FAULT_ACTIVE,
                       ALERT_FILLING_ERROR) == 0);
    CHECK(expect_event(1U, 'F', REPORT_STATUS_FILLING_ERROR, REPORT_FAULT_CLEARED, ALERT_NONE) ==
          0);

    /* Heartbeat every 30 s, each acknowledged (Requirements 3.4, 3.5). */
    heartbeats_before = lb.esp32.heartbeats_sent;
    run_until(AT(6, 30));
    CHECK((lb.esp32.heartbeats_sent - heartbeats_before) >= 55U);
    CHECK(lb.gateway.heartbeats == lb.esp32.heartbeats_sent);
    CHECK(lb.gateway.unreachable_alerts == 0U);

    /* Intake window 07:00-08:00 (Requirements 1.8, 2.12, 2.13). */
    run_until(AT(7, 5));
    esp32_weigh(300);
    run_until(AT(7, 20));
    esp32_weigh(200);
    run_until(AT(7, 21));
    CHECK(expect_event(2U, 'R', REPORT_STATUS_NOT_YET_TAKEN, 0U, ALERT_NONE) == 0);
    CHECK(expect_event(3U, 'R', REPORT_STATUS_TAKEN, 0U, ALERT_NONE) == 0);

    /* Removal outside a window: warning, then put back (Requirement 2.13). */
    run_until(AT(9, 0));
    esp32_weigh(100);
    run_until(AT(9, 5));
    esp32_weigh(200);
    run_until(AT(9, 6));
    CHECK(expect_event(4U, 'R', REPORT_STATUS_UNSCHEDULED_REMOVAL, REPORT_MESSAGE_NO_INTAKE,
                       ALERT_UNSCHEDULED_REMOVAL) == 0);
    CHECK(expect_event(5U, 'R', REPORT_STATUS_TAKEN, 0U, ALERT_NONE) == 0);
    CHECK(!lb.gateway.session_failed && !lb.esp32.session_failed);
    CHECK(lb.esp32.disconnect_requests == 0U);

    /* Connection lost at 10:00 (Requirements 3.2, 3.5). */
    run_until(AT(10, 0));
    disconnect_link();
    run_until(AT(10, 1) + SECONDS(59));
    CHECK(lb.gateway.unreachable_alerts == 0U);
    run_until(AT(10, 3));
    CHECK(lb.gateway.unreachable_alerts == 1U);
    CHECK(lb.gateway.reconnect_attempts >= 1U);
    /* Autonomous evaluation, results buffered on the ESP32. */
    events_before = lb.gateway.event_count;
    run_until(AT(12, 10));
    esp32_weigh(200);
    run_until(AT(12, 20));
    esp32_weigh(0);
    run_until(AT(12, 25));
    CHECK(lb.gateway.unreachable_alerts == 1U);
    CHECK(lb.gateway.event_count == events_before);
    CHECK(report_buffer_count(&lb.esp32.reports) == 2U);

    /* Reconnect at 12:25: new keys, only the time is taken (Req. 3.2). */
    CHECK(connect_link() == 0);
    CHECK(lb.esp32.clock.unix_seconds_at_set ==
          (LOOPBACK_START_UNIX + (int64_t)(AT(12, 25) / UINT64_C(1000))));
    run_until(AT(12, 26));
    CHECK(report_buffer_count(&lb.esp32.reports) == 0U);
    CHECK(expect_event(events_before, 'R', REPORT_STATUS_NOT_YET_TAKEN, 1U, ALERT_NONE) == 0);
    CHECK(expect_event(events_before + 1U, 'R', REPORT_STATUS_TAKEN, 1U, ALERT_NONE) == 0);
    CHECK(link_supervisor_heartbeat_running(&lb.esp32.link));

    /* Day end after the last window (12:00-13:00, Requirements 1.6, 1.7). */
    run_until(AT(13, 0) + SECONDS(5));
    esp32_weigh(0);
    CHECK(lb.esp32.day_end_done);
    CHECK(dose_monitor_state(&lb.esp32.monitor) == DOSE_MONITOR_DAY_ENDED);
    run_until(AT(13, 0) + SECONDS(6));
    CHECK(expect_event(lb.gateway.event_count - 1U, 'D', REPORT_STATUS_TAKEN, 0U, ALERT_NONE) ==
          0);
    /* Boundary of the deep sleep: all reports sent, no heartbeat any more. */
    CHECK(day_end_flush_status(report_buffer_count(&lb.esp32.reports), lb.now_ms, lb.now_ms) ==
          DAY_END_FLUSH_DONE);
    CHECK(!link_supervisor_heartbeat_running(&lb.esp32.link));
    heartbeats_before = lb.esp32.heartbeats_sent;
    run_until(AT(13, 10));
    CHECK(lb.esp32.heartbeats_sent == heartbeats_before);
    /* The gateway does not monitor after DAY_END (Requirement 3.5). */
    CHECK(lb.gateway.unreachable_alerts == 1U);
    CHECK(!lb.gateway.session_failed && !lb.esp32.session_failed);
    CHECK(lb.esp32.disconnect_requests == 0U);

    /*
     * A protected frame of the first session is rejected by the second
     * (new session key, Requirements 4.1-4.3); the session then fails
     * closed, so this check comes last.
     */
    CHECK(lb.old_frame_size > 0U);
    CHECK(secure_channel_open(&lb.gateway.channel, lb.old_frame, lb.old_frame_size, &type,
                              plaintext, sizeof(plaintext), &plaintext_size) != 0);

    secure_channel_clear(&lb.gateway.channel);
    esp32_secure_channel_clear(&lb.esp32.channel);
    return 0;
}

/*
 * A missed last dose: MISSED with the index of the last intake, then
 * DAY_END as the last report, and the warning on the gateway (Req. 1.6).
 */
static int test_missed_last_dose(void)
{
    CHECK(start_programs() == 0);
    CHECK(connect_link() == 0);
    run_until(MINUTES(1));
    esp32_weigh(300);
    run_until(AT(7, 10));
    esp32_weigh(200);
    run_until(AT(13, 0) + SECONDS(5));
    esp32_weigh(200);
    CHECK(lb.esp32.day_end_done);
    run_until(AT(13, 0) + SECONDS(6));
    CHECK(lb.gateway.event_count >= 2U);
    CHECK(expect_event(lb.gateway.event_count - 2U, 'R', REPORT_STATUS_MISSED, 1U,
                       ALERT_MISSED_DOSE) == 0);
    CHECK(expect_event(lb.gateway.event_count - 1U, 'D', REPORT_STATUS_TAKEN, 0U, ALERT_NONE) ==
          0);
    CHECK(report_buffer_count(&lb.esp32.reports) == 0U);
    CHECK(!lb.gateway.session_failed && !lb.esp32.session_failed);
    secure_channel_clear(&lb.gateway.channel);
    esp32_secure_channel_clear(&lb.esp32.channel);
    return 0;
}

/*
 * A wrong pre-shared key: the handshake fails, nothing is sent, and the
 * ESP32 stays without schedule and time (Requirements 3.3, 4.7, 4.9).
 */
static int test_wrong_key_no_schedule(void)
{
    static const uint8_t other_psk[SECURE_CHANNEL_PSK_SIZE] = {
        0x01U, 0x23U, 0x45U, 0x67U, 0x89U, 0xABU, 0xCDU, 0xEFU, 0xFEU, 0xDCU, 0xBAU,
        0x98U, 0x76U, 0x54U, 0x32U, 0x10U, 0x0FU, 0x1EU, 0x2DU, 0x3CU, 0x4BU, 0x5AU,
        0x69U, 0x78U, 0x87U, 0x96U, 0xA5U, 0xB4U, 0xC3U, 0xD2U, 0xE1U, 0xF0U};
    uint8_t client_hello[SECURE_CHANNEL_CLIENT_HELLO_SIZE];
    uint8_t server_hello[SECURE_CHANNEL_SERVER_HELLO_SIZE];
    uint8_t client_finish[SECURE_CHANNEL_CLIENT_FINISH_SIZE];
    size_t client_hello_size = 0U;
    size_t server_hello_size = 0U;
    size_t client_finish_size = 0U;
    size_t unused = 0U;
    bool gateway_established = false;
    bool esp32_established = false;
    int finish_result;

    CHECK(start_programs() == 0);
    CHECK(secure_channel_init(&lb.gateway.channel, SECURE_CHANNEL_ROLE_CLIENT, loopback_psk) == 0);
    CHECK(esp32_secure_channel_init(&lb.esp32.channel, SECURE_CHANNEL_ROLE_SERVER, other_psk) ==
          0);
    CHECK(secure_channel_start(&lb.gateway.channel, client_hello, sizeof(client_hello),
                               &client_hello_size) == 0);
    CHECK(esp32_secure_channel_process_handshake(&lb.esp32.channel, client_hello,
                                                 client_hello_size, server_hello,
                                                 sizeof(server_hello), &server_hello_size,
                                                 &esp32_established) == 0);
    /* The gateway detects the wrong key at the server hello, or the ESP32 at the finish. */
    finish_result = secure_channel_process_handshake(&lb.gateway.channel, server_hello,
                                                     server_hello_size, client_finish,
                                                     sizeof(client_finish), &client_finish_size,
                                                     &gateway_established);
    if (finish_result == 0)
    {
        CHECK(esp32_secure_channel_process_handshake(&lb.esp32.channel, client_finish,
                                                     client_finish_size, NULL, 0U, &unused,
                                                     &esp32_established) != 0);
    }
    CHECK(!esp32_established);
    secure_channel_clear(&lb.gateway.channel);
    esp32_secure_channel_clear(&lb.esp32.channel);
    /* Without a connection: red LED flashing after 15 s, no schedule. */
    run_until(SECONDS(20));
    CHECK(!startup_session_has_schedule(&lb.esp32.session));
    CHECK(lb.esp32.session.no_schedule_shown);
    CHECK(dose_monitor_state(&lb.esp32.monitor) == DOSE_MONITOR_WAIT_SCHEDULE);
    CHECK(lb.gateway.event_count == 0U);
    return 0;
}

/* Run the loopback integration tests on the host. */
int main(void)
{
    if ((test_day_over_loopback() != 0) || (test_missed_last_dose() != 0) ||
        (test_wrong_key_no_schedule() != 0))
    {
        (void)fputs("loopback tests failed\n", stderr);
        return EXIT_FAILURE;
    }
    (void)puts("loopback tests passed");
    return EXIT_SUCCESS;
}
