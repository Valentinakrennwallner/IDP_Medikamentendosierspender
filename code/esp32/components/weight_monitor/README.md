# Weight-monitor component

Per-cycle logic of the weight-measurement thread (Design Document, Chapter 2,
Section 2.1; Chapter 3, ESP32 flowchart; Chapter 6, Section 6.1,
Requirements 2.3 to 2.7). It has no FreeRTOS or hardware dependencies, so it
is unit-tested on the host (`weight_monitor_tests`). The FreeRTOS task that
calls it is `main/weight_task.c`.

It combines three existing parts:

- the sensor-fault state machine (`components/sensor_fault`): measure every
  cycle in the normal state, every 10 s during a fault;
- the stability window (`weight_stability_add()`/`_reset()` in
  `components/weight`): a weight is only passed on once 5 consecutive
  measurements lie at most 0.04 g apart;
- the plausibility checks of the **stable** weight: range -5 g to 100 g
  (Requirement 2.3) and, outside an intake window, at most 5 g from the last
  accepted stable weight (Requirement 2.4). An implausible stable weight is
  confirmed with the next two stable weights (Requirement 2.5); three in a
  row are a sensor fault. After a fault there is no reference until the next
  accepted stable weight;
- "no stable weight for 60 s" (`WEIGHT_MONITOR_NO_STABLE_TIMEOUT_MS`, group
  decision) is a sensor fault as well; it is measured every cycle and ends
  with the first plausible stable weight.

See "Interpretation of Requirements 2.3 to 2.5" in
`components/weight/README.md` for the reason (sensor fault on every coin
removal in the task 21 hardware test).

## Use

```c
if (weight_monitor_measurement_due(&monitor, now_ms))
{
    status = weight_measure(&calibration, &measurement);
    (void)weight_monitor_process(&monitor, status, &measurement, window_active,
                                 now_ms, &output);
    /* output.led_request, output.report_sensor_fault, output.sensor_recovered,
       output.stable_weight_available / stable_weight_grams */
}
```

`weight_monitor_process()` per result:

| Result | Stability window / reference | Output |
|---|---|---|
| faulty sample (normal -> fault) | emptied / dropped | `WEIGHT_MONITOR_LED_FAULT_FLASH`, `report_sensor_fault` (once per fault) |
| faulty recheck during a fault | emptied | nothing; next recheck in 10 s |
| first valid recheck (fault -> normal) | value added / none until the next accepted stable weight | `WEIGHT_MONITOR_LED_OFF`, `sensor_recovered` (once per fault) |
| valid sample, window not yet stable | value added | nothing |
| valid sample, stable and plausible | value added / new reference | `stable_weight_available` with the mean |
| valid sample, stable but implausible (1st, 2nd) | value added | nothing |
| valid sample, 3rd implausible stable weight in a row | emptied / dropped | sensor fault as above |
| 60 s without an accepted stable weight | kept / dropped | sensor fault as above; ends with the next plausible stable weight |

Every `weight_measure()` status other than `WEIGHT_MEASURE_OK` counts as a
fault (fail closed). A stable weight is only passed on in the normal state.
After a fault, 5 fresh measurements are needed before the next stable
weight; when the fault ends, `main/app_led.c` shows the last result colour
of the dose evaluation again.
