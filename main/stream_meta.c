#include "stream_meta.h"

#include <string.h>
#include <strings.h>

#include "util.h"

bool stream_meta_first_url(const char *body, char *out, size_t out_len)
{
    if (body == NULL || out == NULL || out_len == 0) {
        return false;
    }
    out[0] = '\0';

    if (strncmp(body, "[playlist]", 10) == 0) {
        /* PLS: File1=http://... */
        const char *p = body;
        while (*p) {
            if (strncasecmp(p, "File", 4) == 0) {
                const char *eq = strchr(p, '=');
                if (eq) {
                    const char *start = eq + 1;
                    const char *end = start;
                    while (*end && *end != '\r' && *end != '\n') {
                        end++;
                    }
                    if (end > start && strncasecmp(start, "http", 4) == 0) {
                        size_t len = (size_t)(end - start);
                        if (len >= out_len) {
                            len = out_len - 1;
                        }
                        memcpy(out, start, len);
                        out[len] = '\0';
                        return true;
                    }
                }
            }
            p = strpbrk(p, "\r\n");
            if (!p) {
                break;
            }
            p++;
        }
        return false;
    }

    /* M3U: first non-comment line that looks like a URL. */
    const char *p = body;
    while (*p) {
        const char *eol = strpbrk(p, "\r\n");
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len > 0 && p[0] != '#' && strncasecmp(p, "http", 4) == 0) {
            if (len >= out_len) {
                len = out_len - 1;
            }
            memcpy(out, p, len);
            out[len] = '\0';
            return true;
        }
        if (!eol) {
            break;
        }
        p = eol + 1;
    }
    return false;
}

void stream_meta_stream_title(const char *meta, size_t len, char *out, size_t out_len)
{
    if (out == NULL || out_len == 0) {
        return;
    }
    out[0] = '\0';
    if (meta == NULL || len == 0) {
        return;
    }
    const char *start = str_find(meta, len, "StreamTitle='");
    if (start == NULL) {
        return;
    }
    start += 13;
    const char *end = memchr(start, '\'', len - (size_t)(start - meta));
    if (end == NULL || end <= start) {
        return;
    }
    size_t n = (size_t)(end - start);
    if (n >= out_len) {
        n = out_len - 1;
    }
    memcpy(out, start, n);
    out[n] = '\0';
}
