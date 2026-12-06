#include "../components/dosing/dosing.h"

#include <stdio.h>

/*
 * Verify a non-default daily-total tolerance for filling and dose comparisons.
 * Design Document, Chapter 6, Section 6.1, Requirements 2.9 and 2.12.
 */
int main(void)
{
    static const startup_schedule_entry_t entries[] = {{0U, 1009U}};
    const startup_daily_schedule_t schedule = {entries, 1U};
    dosing_table_t table;
    dosing_result_t result = DOSING_RESULT_TAKEN;
    int32_t tolerance_milligrams;
    int status;

    status = dosing_table_create(&schedule, &table);
    if (status != 0)
    {
        (void)printf("Could not create the tolerance test table\n");
        return 1;
    }

    tolerance_milligrams =
        (int32_t)(((int64_t)table.total_milligrams *
                   (int64_t)DOSING_TOLERANCE_PERCENTAGE) /
                  INT64_C(100));

    if ((!dosing_filling_is_correct(&table, table.total_milligrams + tolerance_milligrams)) ||
        (!dosing_filling_is_correct(&table, table.total_milligrams - tolerance_milligrams)) ||
        dosing_filling_is_correct(&table, table.total_milligrams + tolerance_milligrams + 1) ||
        dosing_filling_is_correct(&table, table.total_milligrams - tolerance_milligrams - 1))
    {
        (void)printf("Filling check ignored the configured daily-total tolerance\n");
        return 1;
    }

    status = dosing_evaluate(&table, 1800U, tolerance_milligrams, &result);
    if ((status != 0) || (result != DOSING_RESULT_TAKEN))
    {
        (void)printf("Dose comparison rejected the configured tolerance boundary\n");
        return 1;
    }

    status = dosing_evaluate(&table, 1800U, -tolerance_milligrams, &result);
    if ((status != 0) || (result != DOSING_RESULT_TAKEN))
    {
        (void)printf("Dose comparison rejected the lower tolerance boundary\n");
        return 1;
    }

    status = dosing_evaluate(&table, 1800U, tolerance_milligrams + 1, &result);
    if ((status != 0) || (result != DOSING_RESULT_WRONG_AMOUNT))
    {
        (void)printf("Dose comparison accepted a weight outside the tolerance\n");
        return 1;
    }

    status = dosing_evaluate(&table, 1800U, -tolerance_milligrams - 1, &result);
    if ((status != 0) || (result != DOSING_RESULT_WRONG_AMOUNT))
    {
        (void)printf("Dose comparison accepted a weight below the tolerance\n");
        return 1;
    }

    return 0;
}
