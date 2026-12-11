# Optional PTH1 workers

Build from this directory with `python ../../tools/pin.py build`, or the reviewed
native pin binary with PINSTANT_SDK pointing at this SDK checkout. This builds
an actual freestanding AArch64 game. It is not automatically installed or run.

The main context discovers `<pinstant/pin_threads.h>` through the existing
boot.get_abi callback; no ordinary ABI slot, struct, version or minor changes.
Missing extension is a successful skip. A busy core can reduce this sample to
one or zero workers; it reports the actual count. A successful two-worker run
performs20000 atomic increments, checks independent explicit TLS and joins.

Workers may use only PTH1, atomics and pure code over owned memory. Ordinary ABI
and SDK/libc globals, malloc/free, logging, graphics, input and compiler ELF TLS
are unsupported on workers. This is an opt-in experimental cooperative compute
extension, not pthreads, a general scheduler, CLR PAL or a security sandbox.
The foreground game and OS chores retain their cores. Core3 is shared with the
remote viewer: atomic mailbox contention returns PIN_E_BUSY, never overwrites
the active job. Capability max_workers is a ceiling, not a core reservation.

Heap stacks must be16-byte aligned and at least16384 bytes, remain exclusively
owned until a successful join, and never overlap. A join timeout must not free
them. The sample retains allocations until kernel teardown on error. Explicit
TLS is an opaque per-context pointer, not compiler-generated ELF TLS.

Call yield/wait checkpoints frequently. Home/watcher pauses and exit cancellation
are cooperative; a worker that misses a lifecycle checkpoint for2seconds causes
terminal emergency reset. Worker exceptions also reset. Sessions that bind the
extension cannot snapshot-suspend or switch to the dashboard while retaining
contexts. Returning from pin_main exercises bounded kernel teardown.

The kernel must be built explicitly with USE_APP_THREADS1 and USE_SMP2; current
normal kernels may returnNULL. The supplied integration has host regression and
build evidence. Physical pause/fault-reset/viewer-contention checks remain a
separate gate; older branch diagnostic results do not validate this integration.
