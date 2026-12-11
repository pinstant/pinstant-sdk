// pin_stub.c - tests/host/pgl_fx: just enough of libpin to run samples/fillcost
// on the host against the fake GPU. Escape is "pressed" once the measuring
// has finished and the results screen has been drawn a few times.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
int pin_main(int argc, char **argv);
#include <string.h>
static int done, idle;
uint64_t pin_time_us(void) { static uint64_t t; return t += 16667; }
void pin_log(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); putchar('\n');
    if (strstr(fmt, "FILLCOST done")) done = 1;
}
void pin_input_update(void)
{
    if (done) idle++;
}
int pin_quit_requested(void) { return 0; }
int pin_key_pressed(int key) { return key == 0x29 && idle > 5; }
int main(void) { return pin_main(0, 0); }
