#!/bin/sh
# Build and run the host unit tests (no ESP-IDF required, only a C11 compiler).
set -e
cd "$(dirname "$0")/.."
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

CC="${CC:-cc}"
CFLAGS="-std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I main"

build_and_run() {
    name="$1"
    shift
    echo "== $name"
    $CC $CFLAGS "$@" -o "$OUT/$name"
    "$OUT/$name"
}

build_and_run test_spdif_bmc main/spdif_bmc.c test/test_spdif_bmc.c
build_and_run test_stream_parsers main/stream_meta.c test/test_stream_parsers.c
