# Weight component

`weight_init()` configures HX711 data (DT) on GPIO 33 and clock (SCK) on
GPIO 32.
`weight_read()` waits up to 200 ms for a conversion, reads the 24-bit sample
inside a short critical section, and rejects HX711 limit values (and a
non-finite result). The range and the 5 g change are no longer checked on
single samples (see "Interpretation" below). Supply the commissioning tare
offset and finite, non-zero signed counts-per-gram calibration and serialize
calls from the weight-measurement task.

`weight_measure()` wraps `weight_read()` with the retries of Requirement 2.5:
after a faulty read (timeout or HX711 limit value) the sensor is read up to
two more times, and `WEIGHT_MEASURE_SENSOR_FAULT` is
returned only if both repeated reads are faulty as well. Invalid arguments and
a missing `weight_init()` are returned at once without reading the sensor. The
measurement is written only on `WEIGHT_MEASURE_OK`. Use `weight_measure()` in
the application; `weight_read()` remains the single-read building block.

The 10-second recheck and the fault/resume decisions after
`WEIGHT_MEASURE_SENSOR_FAULT` are handled by the `sensor_fault` component
(Requirements 2.6 and 2.7). The application remains responsible for the
fault indication (LED) and reporting, calibration persistence, and filling
checks. The filling check named `weight_check_filling()` in the Design
Document (Chapter 2, Section 2.1) is `dosing_filling_is_correct()` in
`components/dosing` (see the deviations in its README).

`weight_in_range()` checks a (stable) weight against -5 g to 100 g, both
included (Requirement 2.3). `weight_measure_stable()` measures until the
stability window gives a stable weight (at most a given number of
measurements) and checks its range; the commissioning calibration uses it
for the control measurement.

`weight_measure_raw_mean()` averages `WEIGHT_RAW_MEAN_SAMPLE_COUNT` (10) raw
samples without calibration; a faulty sample aborts the measurement and the
output stays unchanged. `weight_measure_tare()` uses it for the empty
container and returns the tare offset; the commissioning calibration
(Requirement 2.8, component `calibration`) also uses it for the reference
weight and stores the result in NVS (`persistence` component).
`WEIGHT_COUNTS_PER_GRAM` (17660 counts per gram) is the calibration factor of
the assembled load cell, determined with a 1-euro coin (7.5 g) and verified
with a 2-euro coin, a 10-cent coin and tablets to +-0.01 g. It is only the
documented commissioning value: at run time the tare offset and the factor
are loaded from NVS with `persistence_calibration_load()`, and without valid
calibration data no evaluation is performed (fail-closed, no fallback to this
constant).

`weight_stability_add()` keeps the last `WEIGHT_STABLE_SAMPLE_COUNT` (5)
plausible weights. Only if they lie at most
`WEIGHT_STABLE_MAXIMUM_SPREAD_GRAMS` (0.04 g, i.e. +-0.02 g) apart does it
return true and the mean of the five values; use only this value for the
filling check and the dose evaluation. An outlier (placing or removing
tablets, a finger on the tray) stays in the window for five measurements, so
it never changes the LED state. Call `weight_stability_reset()` at start-up
and after every `WEIGHT_MEASURE_SENSOR_FAULT` from `weight_measure()` (single
faulty reads are already retried inside `weight_measure()`).

## Deviations from the Design Document

- HX711 on GPIO 33 (DT) and GPIO 32 (SCK) instead of GPIO 19 and GPIO 18
  (Chapter 2, Section 2.4, Table 4 and Figure 3), because GPIO 18/19 cannot
  be reached on the breadboard of the assembled hardware.

This component implements the weight-measurement module and HX711 timing/pin
requirements in the Design Document, Chapter 2, Sections 2.1, 2.3, and 2.4,
and Chapter 6, Section 6.1, Requirements 2.1-2.5. Calibration and recovery
integration for Requirements 2.6-2.10 remains to be implemented by the
application.

## Interpretation of Requirements 2.3 to 2.5 (fix after the task 21 hardware test)

The Design Document calls "a measurement" faulty if it is below -5 g or above
100 g (Requirement 2.3) or changes by more than 5 g outside an intake window
(Requirement 2.4). Until the fix this was checked on every single HX711
sample, and the two repetitions of Requirement 2.5 followed within about
0.3 s. In the hardware test every removal of a 1-cent coin outside an intake
window caused a sensor fault; the diagnosis showed "change > 5 g" on all three
samples (gripping force on the light container), inside a window never.

Since the fix, "measurement" in Requirements 2.3 and 2.4 means the **stable
weight** (5 samples within 0.04 g):

- single samples: only timeout (Requirement 2.1) and 24-bit limit values
  (Requirement 2.2), with two immediate repetitions (Requirement 2.5);
- stable weight: range -5 g to 100 g (`weight_in_range()`) and, outside an
  intake window, at most 5 g from the last accepted stable weight
  (`components/weight_monitor`); an implausible stable weight is confirmed
  with the next two stable weights (Requirement 2.5) before it is a sensor
  fault;
- in addition (group decision): no stable weight for 60 s is a sensor fault,
  so a permanently unsteady value cannot block the evaluation unnoticed.

A real removal of more than 5 g outside a window, a lasting overload and
electrical faults are still detected; short forces while a tablet is taken
out are not.
