# Native cooperative thread extension

The provider is available by default in SMP stage-2 kernels (USE_SMP>=2), without
a separate threading feature flag. Games choose when to create contexts. Kernels
without the required core-management support return NULL. A test boot hook is
separate and remains disabled in normal firmware.

Include pinstant/pin_threads.h and request boot->get_abi(PIN_THREADS_ABI,
sizeof(struct pin_threads_api)), casting the result to that table type. Validate
major, minor and size. PTH1 (0x50544831) is an extension-discovery namespace, not
an ELF ABI major. ELF notes still declare ordinary v1; its table is unchanged.

## Every program can have workers

Games, the dashboard, screensavers and modal apps, and microapps in front can
all have workers at the same time. Each program has its own set, and the API
is unchanged.

- **Your workers are yours.** You can only join, wake or wait on your own
  workers and words. Another program's activity never wakes, pauses or stops
  yours.
- **Limits.** `query` reports `max_workers` as 12: the most one program may
  have. The console has 16 contexts in all, shared between programs, so
  `create` can return `PIN_E_BUSY` sooner when other programs hold many.
  `context_index` still returns 1..16 for workers (a console-wide slot).
- **Pause is per program.** During a system pause only your workers park,
  at their next checkpoint. They must reach a checkpoint within 2 s.
  The mini-dash keeps game and engine workers running. If a game opts into
  pausing simulation, it must communicate that decision to its workers.
- **Under the dashboard.** A game that keeps running under the dashboard
  keeps its workers running, and its main context can still create and join
  them during its slices. RAM freeze and snapshot suspend remain refused
  while you have live workers.
- **Exit.** Quitting cancels and retires only your workers.
- **Suspend: quiesce, then freeze.** A program with live workers can be
  suspended (frozen in RAM, or snapshotted to the card) only if it opted in
  with `pin_threads_quiesce(t, 1)` (it returns 1 when the console supports
  it: `PIN_THREAD_QUIESCE` in `query`'s flags). Without the opt-in, Suspend
  is not offered for it, as before.
  - **On `PIN_EV_SUSPENDING`:** flush your saves, then stop and join every
    worker, and finish any `main_call` and loading job. You have about two
    seconds. Once none is left the console freezes you after your next frame.
  - **The worker set goes with the freeze.** Main TLS, the shared-core
    request and the opt-in itself are back to their defaults.
  - **On `PIN_EV_RESUMED`** (from RAM, or from the card after a reboot): opt
    in again, ask for the shared core again, set main TLS again if you use
    it, and restart your workers.
  - **Workers still alive at the deadline:** the suspend is called off, the
    console logs it, and `PIN_EV_RESUMED` arrives at once. Restart what you
    stopped and carry on.
- **Background microapps** (resident ticks) still get `PIN_E_ACCES`.

## Worker cores, and asking for the shared core

A console has four cores:
- one runs the system's own chores;
- one runs your main context;
- one (core 2) runs every program's workers;
- the last (core 3) is shared: the dashboard runs there, and so can your
  workers if you ask.

| | Where workers go | `pin_sys_info.cpu_count` |
|---|---|---|
| Default | the worker core | 2 |
| After `pin_threads_shared_core(t, 1)` returned 2 | the worker core, spilling onto the shared core while the worker core is busy | 3 |

```c
const struct pin_threads_api *t = pin_threads_get(pin_boot_info());
int cores = pin_threads_shared_core(t, 1);   /* 2 = both, 1 = the worker core only */
```

- Call it from the main context, **before starting Vulkan or the C thread
  library**: they read `cpu_count` when they start.
- It never fails and needs no version check. It returns 1 when the shared
  core is not granted (a console without threads; a call from a worker),
  and your program runs the same with fewer cores.
- `pin_threads_shared_core(t, 0)` gives it back. The request ends with the
  program.
- The libraries just follow it: the Vulkan runtime and `pin_thread_libc`
  create their workers through the same table, so one call by the game
  covers them. Nothing goes in `pin.json`.

What sharing means. The worker core runs every program's workers in this
order:
1. the program in front;
2. a game running under the dashboard;
3. the rest.

A worker that has waited 20 ms runs next whatever its order, so yours slow
down but never stop. The shared core lends itself only while the dashboard is
not on it, so your workers never delay the dashboard's frames. Do not put
work on a worker that the picture or the sound cannot wait for.

Older consoles. A kernel from before this request (OS 5 and earlier)
spreads every program's workers over both cores without being asked;
`pin_threads_shared_core` sees that the kernel does not offer the request
(`PIN_THREAD_CORE_REQUEST` missing from `query`'s flags), sends nothing and
returns 2. A package built with an older SDK that never asks keeps working
on a new console with its workers on one core. `sdk_min` does not need to
change for this call.

On the wire it is not a new table entry: it is a `create` whose
descriptor has `PIN_THREAD_DESC_CORES | n` in `flags` and no thread; the
number granted comes back through `handle`.

Minor 5 appends worker-only `gpu_wait(fence, timeout_us)` and the
`PIN_THREAD_GPU_WAIT` capability. It cooperatively sleeps until the owner's
fence completes, times out, or a lifecycle request intervenes. Zero timeout
polls; UINT64_MAX waits indefinitely. The OS closes the poll-to-sleep race
with a completion epoch and wakes only registered GPU sleepers. Pause,
resume and cancellation retain their normal checkpoints. Main callers use
the ordinary GPU ABI instead.

For compatibility, if requesting the full table returns NULL, request its
minor-4 prefix with `offsetof(struct pin_threads_api, gpu_wait)`. The Vulkan
platform adapter does this automatically. Check minor >= 5, the returned
size through gpu_wait, and its function pointer before using event waits;
otherwise retain minor-4 polling. Do not read the appended field from an
older table.

Minor 1 appends clock_us at byte 96. The minor-0 prefix remains unchanged. The
clock is raw monotonic microseconds, safe on workers, independent of the app's
pause offset. Capabilities now report PIN_THREAD_MULTIPLEXED and up to 16 logical
worker contexts sharing the worker cores (see above), rather than requiring
one physical core per context. Cooperative scheduling and explicit TLS remain
explicit capability flags.

Minor 2 appends context_index at byte 104. It returns a dense logical context
slot (main=0, workers=1..max_workers), or UINT32_MAX if invalid. A slot may be
reused after a context ends: use current()'s generation to distinguish lifetimes.
This supports the SDK's thread-aware allocator/errno provider without taking
over the application's explicit TLS. See thread-libc.md.

The main game context creates and joins workers. Supply a 16-byte aligned heap
stack of at least 16 KB, retained until successful join or app teardown. Live or
unjoined stacks cannot overlap. Handles contain generations, and stale/already
joined handles are rejected. Creation can return PIN_E_BUSY during boot self-tests
or pool exhaustion. Worker functions return an int or call exit. Completion is
published only after leaving the caller's stack. FPCR/FPSR are preserved across
native context switches. Worker-side create/join is not provided yet.

Workers may use this extension, atomics, owned memory and pin_thread_sync.h.
They must not call ordinary ABI/libpin services or unprotected libc facilities.
Allocation and errno are worker-safe after pin_thread_libc_init; stdio, file
handles and other global-state facilities remain restricted. TLS selects a caller-owned pointer,
not a compiler TLS allocation or destructor system. No kernel TPIDR is reused.
Call yield periodically during computation. Scheduling remains cooperative;
this is not a general preemptive CLR thread PAL yet.

wait_word atomically compares an aligned app-owned uint32 and registers relative
to wake_word. Mismatch returns PIN_E_AGAIN. Wake returns 0 even if the value is
unchanged, so always recheck predicates. Relative monotonic timeouts use zero for
polling and UINT64_MAX for infinite waits. Timeout returns PIN_E_TIMEDOUT without
ending the thread. Publish predicates with release stores and read with acquire.
Native blocked contexts are skipped until wake/deadline/lifecycle notification;
they no longer poll continuously on an otherwise occupied application core.

pin_thread_sync.h provides zero-initialized, nonrecursive mutexes and condition
variables over these primitives. Only the owner may unlock a mutex. A condition
wait returns holding the mutex, including on timeout; predicate checks belong in
a loop under that mutex. Signal one waiter with count=1 or broadcast UINT32_MAX.
The 32-bit notification sequence saturates rather than wrapping; after saturation
waits conservatively yield spurious notifications. Reinitialize an unused object
to regain sleeping behavior. Never reset or free a live synchronization object.
The helpers use no libc, global errno, or ordinary ABI calls and compile as C/C++.

A blocking overlay or watcher pause waits for current-generation acknowledgments
from that program's workers only. Blocked contexts wake for pause, resume and
cancellation. Quit/force-close waits for the program's workers to retire before
reclaiming memory. Missing checkpoints after two seconds or worker faults still
trigger emergency reset. A worker that runs a second without yielding is logged
(there is no preemption). Snapshot and RAM-freeze suspension are refused for a
thread session unless the program opted in to quiescing (see "Every program
can have workers" above); a game can also keep running under the dashboard,
workers included. These are current
limits, not assertions of production fault containment or suspend support.

PTH1 minor 3 appends main_call at byte 112 (table size 120). A worker can request
a callback on the owning foreground main context at its next cooperative pump.
The worker waits for its real result; callbacks are serialized and nested
main_call returns PIN_E_BUSY. Main PTH waits/joins and ordinary yields service
requests. Calls remain pending through pause and are discarded on cancellation
before app memory is reclaimed. The callback and argument/result storage must
belong to the application and remain alive until return.

Callbacks use MAIN TLS/errno and ordinary ABI ownership. They must not exit,
suspend, or wait for a worker that depends on the callback. Do not hold locks
main or the callback needs. This explicit dispatch does not make arbitrary ABI
calls safe directly from workers. Initialize integration on main before workers.
The native Mesa transport uses it for serialized GPU services while preserving
main errno and reporting errors to the requesting worker.

An optional strong __pin_platform_init implementation runs after libpin's heap
and logging/exit hooks are initialized, before C/C++ constructors. Platform
libraries can install their thread/runtime integration here. The SDK supplies
an empty weak definition, so ordinary games retain the existing startup path
and static PIEs never acquire an undefined weak dynamic relocation.

Production gates still include broader worker ABI services, compiler/runtime TLS,
worker-side spawn/join, instruction-level preemption/fault isolation, and
snapshot lifecycle support. The original two-context bootstrap passed on the Pi;
new scheduler hardware evidence is recorded in the companion kni-pinstant report.

Kernels advertising PIN_THREAD_MAIN_CALL_DISPLAY (256) allow display_commit
inside a dispatched main_call callback. The commit still waits for the real
scanout latch, but defers lifecycle pumping until the outer main checkpoint.
Callbacks must still return before exit/suspend or joining a worker that needs
main dispatch. Drivers must query this capability before asynchronous display
callbacks; PTH1 minor 5 alone does not imply it. No table offsets or v1 slots
change. Native Vulkan keeps synchronous presentation when the bit is absent.
