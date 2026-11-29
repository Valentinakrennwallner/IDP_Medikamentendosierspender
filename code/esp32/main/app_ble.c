/*
 * Application BLE thread of the ESP32 (task 18, steps B and C).
 *
 * The NimBLE host task only copies events and STARTUP payloads into a
 * queue (callbacks must return quickly); this thread (priority
 * APP_TASK_PRIORITY_BLE, "medium" in Table 2) processes them with
 * components/startup_session and carries out the requested actions:
 *
 * - set the clock (wall_clock_service_set_unix_time()),
 * - keep a copy of the first valid schedule (app_ble_get_startup_schedule()),
 * - "no schedule and time" on the LED (app_led_set_no_schedule()),
 * - FAULT "no time" active / cleared into the report buffer,
 * - send the buffered reports after the handshake and before ending the
 *   connection (minimal flush, group decision; task 19 adds sending while
 *   connected, heartbeat and reconnect handling),
 * - end the connection, keep advertising (ble_secure_transport_disconnect()).
 *
 * Neither the schedule nor the time nor any report content is logged
 * (Design Document, Chapter 6, Section 6.2, Requirement 4.4).
 */
#include "app_ble.h"

#include <string.h>

#include "app_led.h"
#include "app_tasks.h"
#include "ble_secure_transport.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "report_buffer_service.h"
#include "startup_session.h"
#include "wall_clock_service.h"

static const char *APP_BLE_LOG_TAG = "app_ble";

/* Period of the start-up checks (15 s indication, 10 s STARTUP timeout). */
#define APP_BLE_TICK_MS UINT32_C(1000)
/* Longest wait for one report to be handed to the host task. */
#define APP_BLE_SEND_TIMEOUT_MS UINT32_C(1000)
/* Time for the last notification to leave before the link is ended. */
#define APP_BLE_DISCONNECT_GRACE_MS UINT32_C(500)
/* Longest wait for the link to go down (disconnect and close). */
#define APP_BLE_LINK_TIMEOUT_MS UINT32_C(2000)
#define APP_BLE_QUEUE_LENGTH 4U

typedef enum
{
    APP_BLE_EVENT_CONNECTED = 1,
    APP_BLE_EVENT_DISCONNECTED = 2,
    APP_BLE_EVENT_STARTUP = 3
} app_ble_event_kind_t;

typedef struct
{
    app_ble_event_kind_t kind;
    /* STARTUP only; a size above the buffer marks a payload that was too
     * large to copy (it is rejected by startup_session). */
    size_t size;
    uint8_t payload[STARTUP_SESSION_MAX_PAYLOAD_SIZE];
} app_ble_event_t;

static QueueHandle_t app_ble_queue = NULL;
static TaskHandle_t app_ble_task_handle = NULL;
/* Owned by the BLE thread. */
static startup_session_t app_session;
static app_ble_event_t app_ble_received_event;
/* Filled in the NimBLE host task only (callbacks run one after the other). */
static app_ble_event_t app_ble_host_event;

/* Schedule copy for other tasks, behind schedule_lock. */
static portMUX_TYPE schedule_lock = portMUX_INITIALIZER_UNLOCKED;
static startup_schedule_entry_t schedule_entries[DOSING_MAX_INTAKES];
static size_t schedule_entry_count = 0U;
static bool schedule_valid = false;

/*
 * Monotonic time in milliseconds since boot from esp_timer.
 * Design Document, Chapter 2, Section 2.2 (esp_timer).
 */
static uint64_t app_ble_monotonic_ms(void)
{
    int64_t now_us = esp_timer_get_time();

    return (uint64_t)now_us / UINT64_C(1000);
}

/*
 * Hand one event from the NimBLE host task to the BLE thread without
 * blocking. Returns false if the queue is full. Design Document, Chapter 2,
 * Section 2.3 (callbacks only notify the responsible thread).
 */
static bool app_ble_post(const app_ble_event_t *event)
{
    return (app_ble_queue != NULL) && (xQueueSend(app_ble_queue, event, 0U) == pdTRUE);
}

/*
 * Transport event (NimBLE host task): passed on to the BLE thread.
 * Design Document, Chapter 6, Section 6.1, Requirements 3.1 and 3.2.
 */
static void app_ble_on_event(ble_secure_event_t event, void *context)
{
    (void)context;
    app_ble_host_event.kind = (event == BLE_SECURE_EVENT_ESTABLISHED)
                                  ? APP_BLE_EVENT_CONNECTED
                                  : APP_BLE_EVENT_DISCONNECTED;
    app_ble_host_event.size = 0U;
    if (!app_ble_post(&app_ble_host_event))
    {
        ESP_LOGE(APP_BLE_LOG_TAG, "BLE event queue full: event dropped");
    }
}

/*
 * Authenticated application message (NimBLE host task). STARTUP is copied
 * to the BLE thread; ACKNOWLEDGEMENT is accepted (heartbeat, task 19); any
 * other type is rejected, which closes the connection. Only the message
 * type is logged. Design Document, Chapter 6, Section 6.1, Requirements 1.4
 * and 3.4.
 */
static int app_ble_on_message(secure_channel_message_type_t message_type,
                              const uint8_t *plaintext,
                              size_t plaintext_size,
                              void *context)
{
    int result = -1;

    (void)context;
    if (message_type == SECURE_CHANNEL_MESSAGE_STARTUP)
    {
        app_ble_host_event.kind = APP_BLE_EVENT_STARTUP;
        if ((plaintext != NULL) && (plaintext_size <= sizeof(app_ble_host_event.payload)))
        {
            (void)memcpy(app_ble_host_event.payload, plaintext, plaintext_size);
            app_ble_host_event.size = plaintext_size;
        }
        else
        {
            app_ble_host_event.size = sizeof(app_ble_host_event.payload) + 1U;
        }
        result = app_ble_post(&app_ble_host_event) ? 0 : -1;
        (void)memset(app_ble_host_event.payload, 0, sizeof(app_ble_host_event.payload));
    }
    else if (message_type == SECURE_CHANNEL_MESSAGE_ACKNOWLEDGEMENT)
    {
        result = 0;
    }
    else
    {
        ESP_LOGW(APP_BLE_LOG_TAG, "Unexpected message type %d: closing", (int)message_type);
    }
    return result;
}

/*
 * Send function of the report buffer: hand one report to the host task.
 * Returns true only if the transport accepted it.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
static bool app_ble_send_report(void *context,
                                uint8_t message_type,
                                const uint8_t *payload,
                                size_t length)
{
    secure_channel_message_type_t type;
    bool known = true;

    (void)context;
    switch (message_type)
    {
        case 4U:
            type = SECURE_CHANNEL_MESSAGE_RESULT;
            break;
        case 5U:
            type = SECURE_CHANNEL_MESSAGE_DAY_END;
            break;
        case 6U:
            type = SECURE_CHANNEL_MESSAGE_FAULT;
            break;
        default:
            type = SECURE_CHANNEL_MESSAGE_FAULT;
            known = false;
            break;
    }
    return known && (ble_secure_transport_send_from_task(type, payload, length,
                                                         APP_BLE_SEND_TIMEOUT_MS) ==
                     BLE_SECURE_TRANSPORT_OK);
}

/*
 * Send the buffered reports while connected (minimal flush; the rest stays
 * buffered). Logs only the number of reports. Design Document, Chapter 6,
 * Section 6.1, Requirement 3.2.
 */
static void app_ble_flush_reports(void)
{
    if (ble_secure_transport_is_established() != 0)
    {
        uint32_t sent = report_buffer_service_flush(app_ble_send_report, NULL);


        if (sent != 0U)
        {
            ESP_LOGI(APP_BLE_LOG_TAG, "%u buffered report(s) sent", (unsigned int)sent);
        }
    }
}

/*
 * Keep a copy of the accepted schedule for other tasks.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.5 and 2.11.
 */
static void app_ble_store_schedule(void)
{
    startup_schedule_entry_t entries[DOSING_MAX_INTAKES];
    size_t count = 0U;

    if (startup_session_get_schedule(&app_session, entries, DOSING_MAX_INTAKES, &count))
    {
        portENTER_CRITICAL(&schedule_lock);
        (void)memcpy(schedule_entries, entries, count * sizeof(entries[0]));
        schedule_entry_count = count;
        schedule_valid = true;
        portEXIT_CRITICAL(&schedule_lock);
    }
    (void)memset(entries, 0, sizeof(entries));
}

/*
 * Carry out the actions requested by startup_session: clock, LED, FAULT
 * reports with flush, then end the connection.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.4, 3.2 and 3.3.
 */
static void app_ble_apply(const startup_session_actions_t *actions)
{
    bool reports_queued = false;

    if (actions->set_time && (!wall_clock_service_set_unix_time(actions->unix_seconds)))
    {
        ESP_LOGE(APP_BLE_LOG_TAG, "Received time not accepted by the clock");
    }
    if (actions->show_no_schedule)
    {
        ESP_LOGW(APP_BLE_LOG_TAG,
                 "No schedule and time after 3 attempts: no evaluation, red LED flashing");
        app_led_set_no_schedule(true);
    }
    if (actions->clear_no_schedule)
    {
        app_led_set_no_schedule(false);
    }
    if (actions->report_no_time_active)
    {
        reports_queued =
            report_buffer_service_push_fault(REPORT_STATUS_NO_TIME, REPORT_FAULT_ACTIVE);
    }
    if (actions->report_no_time_cleared)
    {
        reports_queued =
            report_buffer_service_push_fault(REPORT_STATUS_NO_TIME, REPORT_FAULT_CLEARED) ||
            reports_queued;
    }
    if (reports_queued || actions->disconnect)
    {
        app_ble_flush_reports();
    }
    if (actions->disconnect)
    {
        ESP_LOGW(APP_BLE_LOG_TAG, "No valid schedule and time on this connection: disconnecting");
        vTaskDelay(pdMS_TO_TICKS(APP_BLE_DISCONNECT_GRACE_MS));
        if (ble_secure_transport_disconnect(APP_BLE_LINK_TIMEOUT_MS) != BLE_SECURE_TRANSPORT_OK)
        {
            ESP_LOGW(APP_BLE_LOG_TAG, "BLE link did not close within the timeout");
        }
    }
}

/*
 * Process one event from the host task.
 * Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.1,
 * Requirements 1.4, 3.1, 3.2 and 3.3.
 */
static void app_ble_handle_event(const app_ble_event_t *event, uint64_t now_ms)
{
    startup_session_actions_t actions;

    if (event->kind == APP_BLE_EVENT_CONNECTED)
    {
        startup_session_on_connected(&app_session, now_ms);
        ESP_LOGI(APP_BLE_LOG_TAG, "Secure connection established: waiting for schedule and time");
        app_ble_flush_reports();
    }
    else if (event->kind == APP_BLE_EVENT_DISCONNECTED)
    {
        startup_session_on_disconnected(&app_session);
        ESP_LOGI(APP_BLE_LOG_TAG, "Secure connection ended");
    }
    else
    {
        startup_session_result_t result =
            startup_session_on_startup(&app_session, event->payload, event->size, &actions);

        if (result == STARTUP_SESSION_SCHEDULE_ACCEPTED)
        {
            app_ble_store_schedule();
            ESP_LOGI(APP_BLE_LOG_TAG, "Schedule and time received");
        }
        else if (result == STARTUP_SESSION_TIME_UPDATED)
        {
            ESP_LOGI(APP_BLE_LOG_TAG, "Time updated after reconnect");
        }
        else
        {
            ESP_LOGW(APP_BLE_LOG_TAG, "Invalid STARTUP message rejected");
        }
        app_ble_apply(&actions);
    }
}

/*
 * Body of the BLE thread: wait at most one tick for an event, process it,
 * run the periodic start-up checks. Never returns.
 * Design Document, Chapter 2, Section 2.3 (Table 2, priority medium).
 */
static void app_ble_task(void *argument)
{
    startup_session_actions_t actions;

    (void)argument;
    for (;;)
    {
        if (xQueueReceive(app_ble_queue, &app_ble_received_event, pdMS_TO_TICKS(APP_BLE_TICK_MS)) ==
            pdTRUE)
        {
            app_ble_handle_event(&app_ble_received_event, app_ble_monotonic_ms());
            (void)memset(app_ble_received_event.payload, 0,
                         sizeof(app_ble_received_event.payload));
        }
        startup_session_tick(&app_session, app_ble_monotonic_ms(), &actions);
        app_ble_apply(&actions);
    }
}

/*
 * Start the BLE thread first (so that no event is lost) and then the
 * transport. Design Document, Chapter 6, Section 6.1, Requirements 3.1 and
 * 3.3, and Section 6.2, Requirement 4.7.
 */
bool app_ble_start(const uint8_t psk[SECURE_CHANNEL_PSK_SIZE])
{
    bool started = false;

    if ((psk != NULL) && (app_ble_task_handle == NULL))
    {
        startup_session_init(&app_session, app_ble_monotonic_ms());
        app_ble_queue = xQueueCreate(APP_BLE_QUEUE_LENGTH, sizeof(app_ble_event_t));
        if ((app_ble_queue != NULL) &&
            (xTaskCreate(app_ble_task, "ble_app", APP_TASK_STACK_BLE_BYTES, NULL,
                         APP_TASK_PRIORITY_BLE, &app_ble_task_handle) == pdPASS))
        {
            started = (ble_secure_transport_start(psk, app_ble_on_message, app_ble_on_event,
                                                  NULL) == 0);
        }
    }
    if (!started)
    {
        ESP_LOGE(APP_BLE_LOG_TAG, "BLE could not be started: no schedule and time");
        app_led_set_no_schedule(true);
    }
    return started;
}

/*
 * True while an authenticated connection exists. Design Document,
 * Chapter 6, Section 6.1, Requirement 3.2.
 */
bool app_ble_is_connected(void)
{
    return (ble_secure_transport_is_established() != 0);
}

/*
 * Close the BLE connection for good before deep sleep. Design Document,
 * Chapter 6, Section 6.1, Requirement 1.7.
 */
void app_ble_close(void)
{
    if (ble_secure_transport_close(APP_BLE_LINK_TIMEOUT_MS) != BLE_SECURE_TRANSPORT_OK)
    {
        ESP_LOGW(APP_BLE_LOG_TAG, "BLE link did not close within the timeout");
    }
}

/*
 * Copy the accepted schedule. Design Document, Chapter 6, Section 6.1,
 * Requirements 1.5, 2.9 and 2.11.
 */
bool app_ble_get_startup_schedule(startup_schedule_entry_t *entries,
                                  size_t entry_capacity,
                                  size_t *entry_count)
{
    bool copied = false;

    if ((entries != NULL) && (entry_count != NULL))
    {
        portENTER_CRITICAL(&schedule_lock);
        if (schedule_valid && (schedule_entry_count <= entry_capacity))
        {
            (void)memcpy(entries, schedule_entries,
                         schedule_entry_count * sizeof(schedule_entries[0]));
            *entry_count = schedule_entry_count;
            copied = true;
        }
        portEXIT_CRITICAL(&schedule_lock);
    }
    return copied;
}
