#include "bounded_text.h"

#include <string.h>

/*
 * Copy with snprintf("%s") semantics: truncate to capacity - 1 characters and
 * always terminate.
 * Design Document, Chapter 6, Section 6.3, Requirement 6.1.
 */
bool bounded_text_copy(char *destination, size_t capacity, const char *source)
{
    bool complete = false;

    if ((destination != NULL) && (source != NULL) && (capacity > 0U))
    {
        size_t index = 0U;

        while ((index < (capacity - 1U)) && (source[index] != '\0'))
        {
            destination[index] = source[index];
            index++;
        }
        destination[index] = '\0';
        complete = (source[index] == '\0');
    }

    return complete;
}

/*
 * Append a whole part or nothing; the text stays NUL-terminated.
 * Design Document, Chapter 6, Section 6.3, Requirement 6.1.
 */
bool bounded_text_append(char *text, size_t capacity, size_t *length, const char *part)
{
    bool fits = false;

    if ((text != NULL) && (length != NULL) && (part != NULL) && (*length < capacity))
    {
        size_t part_length = strlen(part);

        if (part_length < (capacity - *length))
        {
            (void)memcpy(&text[*length], part, part_length);
            *length += part_length;
            text[*length] = '\0';
            fits = true;
        }
    }

    return fits;
}
