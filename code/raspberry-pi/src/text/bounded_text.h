#ifndef BOUNDED_TEXT_H
#define BOUNDED_TEXT_H

#include <stdbool.h>
#include <stddef.h>

/*
 * Bounded string copy and concatenation without <stdio.h> (MISRA C:2012
 * Rule 21.6). Used instead of snprintf(..., "%s", ...) in bluez_central.c
 * and telegram.c.
 * Design Document, Chapter 6, Section 6.3, Requirement 6.1.
 */

/*
 * Copy source into destination with the result of
 * snprintf(destination, capacity, "%s", source): at most capacity - 1
 * characters are copied (truncated if longer) and the result is always
 * NUL-terminated. A capacity of 0 writes nothing. Returns true if the whole
 * source was copied and false if it was truncated or an argument is NULL.
 * Design Document, Chapter 6, Section 6.3, Requirement 6.1.
 */
bool bounded_text_copy(char *destination, size_t capacity, const char *source);

/*
 * Append part to the NUL-terminated text of *length characters in a buffer
 * of capacity bytes. The part is appended completely or not at all: if it
 * does not fit (including the NUL), text and *length stay unchanged and
 * false is returned.
 * Design Document, Chapter 6, Section 6.3, Requirement 6.1.
 */
bool bounded_text_append(char *text, size_t capacity, size_t *length, const char *part);

#endif
