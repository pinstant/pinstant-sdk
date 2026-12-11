// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
//
// pin_time_us for host programs that link libpinsys without libpin's start.c
// (tests/host/run_bridge_tests.py builds tests/host/test_pinsys.c with it).
#include <pinstant/pin.h>

uint64_t pin_time_us(void) { return __pin_abi->time_us(); }
