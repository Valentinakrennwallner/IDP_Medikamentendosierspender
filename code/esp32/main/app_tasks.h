#ifndef APP_TASKS_H
#define APP_TASKS_H

/*
 * FreeRTOS priorities and stack sizes of the ESP32 threads. The order
 * follows Table 2 (safety before communication before logging): "high" = 5,
 * "medium" = 4, "low" = 2. Weight measurement and dose evaluation are both
 * "high" and therefore share one priority.
 * Design Document, Chapter 2, Section 2.3 (Table 2).
 *
 * Threads: weight measurement and dose evaluation (task 21), BLE
 * application thread with the heartbeat (tasks 18, 19) and the logging
 * thread (components/app_log, task 5, created with APP_LOG_TASK_PRIORITY,
 * which app_main.c checks against APP_TASK_PRIORITY_LOGGING).
 * APP_TASK_PRIORITY_HEARTBEAT is unused: the heartbeat runs in the BLE
 * thread (task 19). The NimBLE host task itself has the priority fixed by
 * ESP-IDF (21).
 */

#define APP_TASK_PRIORITY_WEIGHT 5U
#define APP_TASK_PRIORITY_EVALUATION 5U
#define APP_TASK_PRIORITY_BLE 4U
#define APP_TASK_PRIORITY_HEARTBEAT 4U
#define APP_TASK_PRIORITY_LOGGING 2U

/* Stack size of the weight-measurement thread in bytes (ESP-IDF unit). */
#define APP_TASK_STACK_WEIGHT_BYTES 4096U

/* Stack size of the dose-evaluation thread in bytes (ESP-IDF unit). */
#define APP_TASK_STACK_EVALUATION_BYTES 4096U

/* Stack size of the BLE application thread in bytes (ESP-IDF unit). */
#define APP_TASK_STACK_BLE_BYTES 4096U

#endif
