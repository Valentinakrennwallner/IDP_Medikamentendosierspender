# Bounded text module

Small string helpers that replace `snprintf()` in production code of the
gateway, so that no source outside the logging module needs `<stdio.h>`
(MISRA C:2012 Rule 21.6; Design Document, Chapter 6, Section 6.3,
Requirement 6.1). Tested on the host (`bounded_text_tests`).

- `bounded_text_copy()` gives exactly the result of
  `snprintf(destination, capacity, "%s", source)`: at most `capacity - 1`
  characters, always NUL-terminated, nothing written for capacity 0. It
  returns `false` if the source was truncated. Used by `bluez_central.c`
  for the D-Bus object paths, the device address and the adapter path.
- `bounded_text_append()` appends a whole string or nothing and reports
  `false` if it does not fit. Used by `telegram.c` to build the request URL
  and the POST body; a request that does not fit is not sent.

The module allocates nothing and logs nothing.
