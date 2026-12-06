#include "alerts.h"

#include <stddef.h>

/*
 * Map a RESULT status to its warning: wrong amount, unscheduled removal and
 * missed dose are warned about; taken and not yet taken are not.
 * Design Document, Chapter 6, Section 6.1, Requirements 1.6 and 2.13.
 */
alert_t alert_from_result(report_status_t status)
{
    alert_t alert = ALERT_NONE;

    switch (status)
    {
    case REPORT_STATUS_WRONG_AMOUNT:
        alert = ALERT_WRONG_AMOUNT;
        break;
    case REPORT_STATUS_UNSCHEDULED_REMOVAL:
        alert = ALERT_UNSCHEDULED_REMOVAL;
        break;
    case REPORT_STATUS_MISSED:
        alert = ALERT_MISSED_DOSE;
        break;
    default:
        /* Taken, not yet taken, or not a RESULT status: no warning. */
        alert = ALERT_NONE;
        break;
    }

    return alert;
}

/*
 * Map an active FAULT to its warning. Cleared faults and statuses that are
 * not FAULT statuses need no warning.
 * Design Document, Chapter 6, Section 6.1, Requirements 2.6, 2.10 and 3.3.
 */
alert_t alert_from_fault(report_status_t status,
                         report_fault_state_t fault_state)
{
    alert_t alert = ALERT_NONE;

    if (fault_state == REPORT_FAULT_ACTIVE)
    {
        switch (status)
        {
        case REPORT_STATUS_SENSOR_FAULT:
            alert = ALERT_SENSOR_FAULT;
            break;
        case REPORT_STATUS_FILLING_ERROR:
            alert = ALERT_FILLING_ERROR;
            break;
        case REPORT_STATUS_NO_TIME:
            alert = ALERT_DISPENSER_WITHOUT_SCHEDULE;
            break;
        default:
            /* A RESULT status in a FAULT report: no warning. */
            alert = ALERT_NONE;
            break;
        }
    }

    return alert;
}

/*
 * Look up the fixed text of an alert; NULL for ALERT_NONE and for values
 * outside the enumeration.
 * Design Document, Chapter 6, Section 6.2, Requirement 4.5.
 */
const char *alert_text(alert_t alert)
{
    /*
     * Telegram texts, indexed by alert_t. German like the reminder text of the
     * schedule module, plain ASCII (no umlauts) so that no implementation-defined
     * source characters are needed, and without digits or '%' so that no number
     * from the system can appear in a warning. ALERT_NONE has no text.
     */
    static const char *const alert_texts[ALERT_COUNT] = {
        NULL,
        "Warnung: Der Medikamentenspender hat keine korrekte Uhrzeit. "
        "Bis auf Weiteres werden keine Erinnerungen gesendet.",
        "Warnung: Die Konfiguration des Medikamentenspenders fehlt oder ist "
        "fehlerhaft. Bitte das Pflegepersonal informieren.",
        "Warnung: Sensorfehler am Medikamentenspender. Die Einnahme wird "
        "derzeit nicht kontrolliert.",
        "Warnung: Im Medikamentenspender liegt nicht die richtige Tagesmenge.",
        "Warnung: Es wurde eine falsche Menge entnommen.",
        "Warnung: Es wurden Medikamente zu einer falschen Zeit entnommen.",
        "Warnung: Eine Dosis wurde nicht eingenommen.",
        "Warnung: Der Medikamentenspender ist nicht erreichbar.",
        "Warnung: Der Medikamentenspender hat keinen Einnahmeplan und "
        "kontrolliert die Einnahme nicht."};
    const char *text = NULL;

    if ((alert > ALERT_NONE) && (alert < ALERT_COUNT))
    {
        text = alert_texts[alert];
    }

    return text;
}
