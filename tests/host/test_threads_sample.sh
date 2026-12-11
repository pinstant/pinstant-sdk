#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
${CC:-cc} -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -Iinclude tests/host/test_threads_sample.c samples/workers/src/main.c \
    -Wl,--wrap=malloc -Wl,--wrap=free -o "$work/sample"
for mode in unsupported legacy4 two one none timeout create-error; do "$work/sample" "$mode"; done
