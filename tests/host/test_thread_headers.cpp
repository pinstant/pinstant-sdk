// SPDX-License-Identifier: MIT
#include <pinstant/pin_thread_sync.h>
static_assert(sizeof(pin_thread_caps) == 24, "PTH1 capability prefix");
static_assert(sizeof(pin_thread_desc) == 48, "PTH1 creation descriptor");
static_assert(offsetof(pin_threads_api, clock_us) == 96, "minor 0 table is a frozen prefix");
static_assert(offsetof(pin_threads_api, context_index) == 104, "minor 1 table is a frozen prefix");
static_assert(offsetof(pin_threads_api, main_call) == 112, "minor 2 is a frozen prefix");
static_assert(offsetof(pin_threads_api, gpu_submit_cl) == 120, "minor 3 is a frozen prefix");
static_assert(offsetof(pin_threads_api, gpu_poll) == 128, "minor 4 CL slot");
static_assert(offsetof(pin_threads_api, gpu_wait) == 136, "minor 4 is a frozen prefix");
static_assert(offsetof(pin_threads_api, gpu_submit_csd) == 144, "minor 5 is a frozen prefix");
static_assert(sizeof(pin_threads_api) == 152, "minor 6 appends worker compute admission");
int main() { return pin_thread_sync_available(nullptr) ? 1 : 0; }
