/*
 * Stub of the application BLE interface (app_ble.h) until the start-up
 * connection and the heartbeat exist (tasks 18 and 19, which replace this
 * file). BLE is not started yet, so there is never a connection and
 * nothing to close.
 */
#include "app_ble.h"

/*
 * Stub: BLE is not started yet, so there is no connection.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
bool app_ble_is_connected(void)
{
    return false;
}

/*
 * Stub: BLE is not started yet, so there is nothing to close.
 * Design Document, Chapter 6, Section 6.1, Requirement 1.7.
 */
void app_ble_close(void)
{
}
