#include "link_supervisor.h"

#include <stddef.h>

/* Context of the heartbeat_client callbacks for one invocation. */
typedef struct
{
    link_supervisor_send_fn send;
    void *send_context;
    link_supervisor_actions_t *actions;
} link_supervisor_invocation_t;

/*
 * Reset all actions to "nothing to do".
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
static void link_supervisor_clear_actions(link_supervisor_actions_t *actions)
{
    actions->flush_reports = false;
    actions->disconnect = false;
    actions->autonomous_entered = false;
}

/*
 * heartbeat_client callback: send one heartbeat through the caller.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.4.
 */
static int link_supervisor_send(void *context)
{
    const link_supervisor_invocation_t *invocation = (const link_supervisor_invocation_t *)context;
    int result = -1;

    if ((invocation != NULL) && (invocation->send != NULL))
    {
        result = invocation->send(invocation->send_context);
    }
    return result;
}

/*
 * heartbeat_client callback: request the disconnect (2 min without
 * acknowledgement). Design Document, Chapter 6, Section 6.1,
 * Requirement 3.2.
 */
static int link_supervisor_disconnect(void *context)
{
    const link_supervisor_invocation_t *invocation = (const link_supervisor_invocation_t *)context;

    if ((invocation != NULL) && (invocation->actions != NULL))
    {
        invocation->actions->disconnect = true;
    }
    return 0;
}

/*
 * heartbeat_client callback: report the start of the autonomous mode.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
static int link_supervisor_autonomous(void *context)
{
    const link_supervisor_invocation_t *invocation = (const link_supervisor_invocation_t *)context;

    if ((invocation != NULL) && (invocation->actions != NULL))
    {
        invocation->actions->autonomous_entered = true;
    }
    return 0;
}

/*
 * heartbeat_client callback: reconnect step. The ESP32 advertises
 * continuously after every disconnect (BLE peripheral); the Raspberry Pi
 * reconnects every 5 s, so nothing is to do here.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
static int link_supervisor_reconnect(void *context)
{
    (void)context;
    return 0;
}

static const heartbeat_client_ops_t link_supervisor_ops = {
    link_supervisor_send,
    link_supervisor_disconnect,
    link_supervisor_autonomous,
    link_supervisor_reconnect,
};

/*
 * Start without a connection. Design Document, Chapter 6, Section 6.1,
 * Requirement 3.2.
 */
void link_supervisor_init(link_supervisor_t *supervisor)
{
    if (supervisor != NULL)
    {
        heartbeat_client_init(&supervisor->heartbeat);
        supervisor->authenticated = false;
        supervisor->heartbeat_running = false;
        supervisor->day_end_sent = false;
    }
}

/*
 * Handshake completed; the heartbeat waits for a valid STARTUP.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
void link_supervisor_on_authenticated(link_supervisor_t *supervisor)
{
    if (supervisor != NULL)
    {
        supervisor->authenticated = true;
    }
}

/*
 * Valid STARTUP on this connection: start the heartbeat.
 * Design Document, Chapter 3 (ESP32 flowchart), and Chapter 6, Section 6.1,
 * Requirement 3.4.
 */
void link_supervisor_on_startup_valid(link_supervisor_t *supervisor, uint64_t now_ms)
{
    if ((supervisor != NULL) && supervisor->authenticated && (!supervisor->day_end_sent) &&
        (!supervisor->heartbeat_running))
    {
        (void)heartbeat_client_on_connected(&supervisor->heartbeat, now_ms);
        supervisor->heartbeat_running = true;
    }
}

/*
 * Pass an acknowledgement to heartbeat_client while the heartbeat runs.
 * Design Document, Chapter 6, Section 6.1, Requirement 3.2.
 */
int link_supervisor_on_acknowledgement(link_supervisor_t *supervisor, uint64_t now_ms)
{
    int result = -1;

    if ((supervisor != NULL) && supervisor->heartbeat_running)
    {
        result = heartbeat_client_on_acknowledgement(&supervisor->heartbeat, now_ms);
    }
    return result;
}

/*
 * Connection ended: autonomous mode (once), heartbeat stopped until the
 * next valid STARTUP. Design Document, Chapter 6, Section 6.1,
 * Requirement 3.2.
 */
void link_supervisor_on_disconnected(link_supervisor_t *supervisor,
                                     uint64_t now_ms,
                                     link_supervisor_actions_t *actions)
{
    link_supervisor_invocation_t invocation;

    if ((supervisor == NULL) || (actions == NULL))
    {
        return;
    }
    link_supervisor_clear_actions(actions);
    invocation.send = NULL;
    invocation.send_context = NULL;
    invocation.actions = actions;
    if (supervisor->heartbeat_running)
    {
        /* Enters the autonomous mode only if heartbeat_client still
         * considered the connection up (not after its own timeout). */
        (void)heartbeat_client_on_disconnected(&supervisor->heartbeat, now_ms,
                                               &link_supervisor_ops, &invocation);
    }
    supervisor->authenticated = false;
    supervisor->heartbeat_running = false;
}

/*
 * DAY_END handed to the transport: no more heartbeats.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.7 and 3.5.
 */
void link_supervisor_on_day_end_sent(link_supervisor_t *supervisor)
{
    if (supervisor != NULL)
    {
        supervisor->day_end_sent = true;
        supervisor->heartbeat_running = false;
    }
}

/*
 * Periodic step: flush, heartbeat, acknowledgement timeout.
 * Design Document, Chapter 6, Section 6.1, Requirements 3.2 and 3.4.
 */
void link_supervisor_tick(link_supervisor_t *supervisor,
                          uint64_t now_ms,
                          uint32_t pending_reports,
                          link_supervisor_send_fn send,
                          void *send_context,
                          link_supervisor_actions_t *actions)
{
    link_supervisor_invocation_t invocation;

    if ((supervisor == NULL) || (actions == NULL))
    {
        return;
    }
    link_supervisor_clear_actions(actions);
    actions->flush_reports = supervisor->authenticated && (pending_reports > 0U);
    if (supervisor->heartbeat_running)
    {
        invocation.send = send;
        invocation.send_context = send_context;
        invocation.actions = actions;
        (void)heartbeat_client_tick(&supervisor->heartbeat, now_ms, &link_supervisor_ops, &invocation);
    }
}

/*
 * True while the heartbeat runs. Design Document, Chapter 6, Section 6.1,
 * Requirement 3.4.
 */
bool link_supervisor_heartbeat_running(const link_supervisor_t *supervisor)
{
    return (supervisor != NULL) && supervisor->heartbeat_running;
}
