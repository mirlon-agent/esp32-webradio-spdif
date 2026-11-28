#pragma once

#include <stddef.h>
#include <string.h>
#include <strings.h>

/* Small string helpers shared by the firmware modules. */

static inline void copy_bounded(char *dst, size_t len, const char *src)
{
    if (len == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    strncpy(dst, src, len - 1);
    dst[len - 1] = '\0';
}

/* Length-limited, NUL-terminator-safe needle search (newlib's memmem is not
 * portably declared, and the haystack here often is not NUL terminated). */
static inline const char *str_find(const char *hay, size_t hay_len, const char *needle)
{
    size_t n = strlen(needle);
    if (n == 0 || hay_len < n) {
        return NULL;
    }
    for (size_t i = 0; i + n <= hay_len; i++) {
        if (memcmp(hay + i, needle, n) == 0) {
            return hay + i;
        }
    }
    return NULL;
}

static inline const char *str_find_nocase(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    if (n == 0) {
        return NULL;
    }
    for (const char *p = hay; *p; p++) {
        if (strncasecmp(p, needle, n) == 0) {
            return p;
        }
    }
    return NULL;
}
