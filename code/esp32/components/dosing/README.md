# Dosing component

Implements the dose evaluation and intake monitoring module (Design Document,
Chapter 2, Section 2.1, safety module 2) as pure logic without hardware
dependencies, so it is unit-tested on the host (`dosing_tests`).

- `dosing_table_create()` builds the table of expected weights from the
  received schedule (Requirement 2.11, Table 6): an initial row before the
  first intake, one 1 h window row per intake and a row for each gap between
  windows. Rows are contiguous from midnight to the end of the last window.
- `dosing_filling_is_correct()` performs the start-up filling check
  (Requirement 2.9).
- `dosing_evaluate()` compares the measured weight with the row for the
  current time (Requirements 1.6, 1.8, 2.12, 2.13) and returns a result that
  maps to the LED states of Table 1. Outside an intake window, a weight that
  does not correspond to W_after is classified by the sign of the deviation
  (all three results are red and count as deviations):
  - below W_after: `DOSING_RESULT_UNSCHEDULED_REMOVAL`;
  - above W_after after an ended window (gap row): `DOSING_RESULT_MISSED`;
  - above W_after before the first window (initial row):
    `DOSING_RESULT_UNEXPECTED_INCREASE`.
- `dosing_table_find_row()` returns the row that contains a time (from
  inclusive, to exclusive), or NULL at or after the end of the last window.
  `dosing_evaluate()` and the ESP32 clock (`components/wall_clock`) use it.
- `dosing_result_is_deviation()` marks results that must be reported to the
  Raspberry Pi as a warning.

Inputs are seconds since local midnight and weights in milligrams. The caller
converts the HX711 reading (grams) and the received Unix time accordingly and
only passes plausible measurements (Requirement 2).

## Deviations from the Design Document

- Function names (names only, behaviour as specified): Chapter 2,
  Section 2.1 names `table_create()` and `dose_evaluate()`; the
  implementation uses `dosing_table_create()` and `dosing_evaluate()`, with
  the prefix of the dosing component like all its functions. The functions
  were not renamed.
- Chapter 2, Section 2.1 names `weight_check_filling()` as a function of the
  weight module. The filling check is `dosing_filling_is_correct()` in this
  component (comparison of the weight with the day's total within the
  tolerance), because it needs the received schedule and the tolerance of
  the dose evaluation; `dose_monitor_check_filling()` in
  `components/dose_monitor` uses it for the flashing, the report and the
  10 s recheck (Requirements 2.9 and 2.10). The weight component itself has
  no filling check.

## Assumptions not fixed in the Design Document

- Tolerance for "corresponds to": `DOSING_TOLERANCE_MILLIGRAMS` = 50 mg,
  fixed (group decision, see "Tolerance" below).
- Weight of one tablet for the blue/red decision (Requirement 1.8):
  `DOSING_MIN_TABLET_WEIGHT_MILLIGRAMS` (100 mg, lightest tablet in Table 6).
  The ESP32 does not receive per-tablet weights; sending them from the
  Raspberry Pi would require a protocol change.
- Schedules are rejected if they contain more than `DOSING_MAX_INTAKES`
  intakes, overlapping intake windows, a window extending past midnight, or a
  total weight above the 100 g load cell capacity.
- Before the first intake window, a correctly filled container evaluates as
  "taken" (green), because Requirement 2.12 compares with W_after first.
- A weight above W_after before the first intake window is reported as
  `DOSING_RESULT_UNEXPECTED_INCREASE`, not as a removal or a missed dose. The
  filling check (Requirements 2.9, 2.10) only runs at start-up, so it does not
  cover an increase during normal operation.

## Tolerance (group decision, 2026-11-29)

The Design Document requires comparisons "within the tolerance"
(Chapter 6, Section 6.1, Requirements 2.9 and 2.12; Chapter 1, Section 1.2,
Table 1) but gives no value. The group fixed it as an **absolute value of
50 mg** (`DOSING_TOLERANCE_MILLIGRAMS`). This is a specification of the
Design Document, not a change of it. The same value applies to the filling
check (`dosing_filling_is_correct()`), the comparison with W_after and
W_before (`dosing_evaluate()`) and the day-end check (`components/day_end`).

Measurements on the assembled scale (HX711, 100 g load cell):

| Source | Measured |
|---|---|
| Noise of a stable reading | about +-3 to 5 mg |
| Zero drift and calibration error together | up to about 20 mg |
| Lightest tablet tested | 270 mg |
| Lightest tablet measured (Sofran) | about 27 mg |

Rationale:

- 50 mg lies safely above the measurement error (about 20 mg) and clearly
  below the lightest tested tablet (270 mg).
- A dose is detected reliably if one tablet weighs at least about 70 mg
  (tolerance plus measurement error), so that a missing tablet cannot fall
  within the tolerance.
- Comparison is a closed interval: a deviation of exactly 50 mg counts as
  "corresponds", 51 mg does not, above and below the expected weight (host
  tests `dosing_tests`: filling check and comparison with W_after;
  `day_end_tests`: day-end check).

**System limit:** tablets lighter than about 70 mg (e.g. Sofran, about
27 mg) cannot be detected reliably; a missing tablet of that weight may be
counted as taken. Such medication is not suitable for weight-based checking
with this scale.

**Rejected alternative:** a tolerance of 5 % of the daily amount (GitHub
issue #1, original prompt of task 1). It only works for daily amounts
between about 400 mg (5 % = 20 mg, at the measurement error) and 5000 mg
(5 % = 250 mg, about one light tablet), so it was not adopted.

**Interaction with the blue rule (Requirement 1.8):** blue means a deviation
above the tolerance but below `DOSING_MIN_TABLET_WEIGHT_MILLIGRAMS`
(100 mg), i.e. 51 to 99 mg. With doses of only 100 mg every weight between
W_after and W_before lies within the tolerance of one of them, so blue then
only occurs below W_after.

**Still open (separate decision):** whether the comparison uses the target
value W_after of the table (current implementation, as in the Design
Document) or the change since the last stable measurement. Until then the
target value is used.

## Known limitations

- Tolerance and prototype mechanics (end-to-end test of 2026-12-07): with the
  load cell fixed with tape and calibrated with a single 7.5 g coin, 50 mg
  proved very tight. Two 1-cent coins (4.6 g) were never accepted as the
  filling, the calibration coin was, and the removal of the coin was rated
  "wrong amount". The value stays 50 mg; a firm mounting, a calibration with
  a heavier reference weight or a larger tolerance is a team decision (see
  `docs/tasklist.md`, task 27, finding (a)).
- The evaluation is stateless (current row and current weight only). An
  overdose inside an intake window (`DOSING_RESULT_WRONG_AMOUNT`) therefore
  becomes `DOSING_RESULT_UNSCHEDULED_REMOVAL` once the window has ended.
