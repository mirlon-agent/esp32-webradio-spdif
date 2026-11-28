#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Pure, host-testable parsers for the odd bits of streaming radio protocol. */

/* Extracts the first playable URL from an M3U or PLS playlist body.
 * Returns false when no entry is found. */
bool stream_meta_first_url(const char *body, char *out, size_t out_len);

/* Extracts StreamTitle from one ICY metadata block (the 16-byte-multiple
 * payload that follows the length byte). Always NUL terminates `out`. */
void stream_meta_stream_title(const char *meta, size_t len, char *out, size_t out_len);
