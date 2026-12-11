#!/bin/sh
# Build and run tests/host/test_shell_licence.c: libpinshell's licence parsing, on the same
# host build as the other libpinshell tests (build_pinshell.sh with another test source).
# SPDX-License-Identifier: MIT
set -e
S=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-${TMPDIR:-/tmp}/shell_licence_test.exe}
TEST_SRC="$S/tests/host/test_shell_licence.c" sh "$S/tests/host/build_pinshell.sh" "$OUT"
"$OUT"
