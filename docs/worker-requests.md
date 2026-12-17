# Worker requests: files and sockets from worker threads

Worker threads (`<pinstant/pin_threads.h>`, threads-experimental.md) may not
call the ordinary ABI or libpin: the console's file system and network stack
take one caller at a time. `main_call` gets round that by running the work
on your main thread, which then stalls. **Worker requests** let the worker
make the call itself: it posts a request, the console carries it out on its
system core with your program's permissions and folders, and the worker
sleeps until the answer is there. Your main thread is not involved.

```c
#include <pinstant/pin_req.h>
const struct pin_req_api *rq = pin_req_get(pin_boot_info());   // NULL: not on this console
```

An optional side table (`PIN_REQ_ABI`, "WRQ1"), like the transfer card or
control hints: nothing in the ordinary ABI changes and `sdk_min` need not
move. Get it on the main thread; use it from any thread of your program.

## Calls

The helpers each make one request and wait for it (call them from a
worker; each is a lifecycle checkpoint like `yield`):

| Helper | Does | Returns |
|---|---|---|
| `pin_req_open(rq, root, path, flags)` | open a file, or a folder with `PIN_O_DIRECTORY` | a handle |
| `pin_req_read / write(rq, h, buf, n)` | up to 64 KB per call | bytes |
| `pin_req_seek(rq, h, off, whence)` | | the new position |
| `pin_req_readdir(rq, h, &dirent)` | the next entry of an open folder | 1, 0 at the end |
| `pin_req_stat(rq, root, path, &st)` | | 0 |
| `pin_req_close(rq, h)` | | 0 |
| `pin_req_resolve(rq, host, &ip, timeout_us)` | a name lookup (0 = 10 s) | 1 |
| `pin_req_connect(rq, ip, port)` | a TCP connection, still connecting | a socket |
| `pin_req_net_state(rq, s, wait_us)` | `PIN_NET_S_*`, waiting while connecting | |
| `pin_req_send / recv(rq, s, p, n, wait_us)` | waiting up to wait_us for room / data | bytes, `PIN_E_EOF` |
| `pin_req_net_close(rq, s, abort)` | | 0 |

Roots, flags, errors and structs are the ordinary ones (`PIN_ROOT_SAVE`,
`PIN_O_*`, `PIN_E_*`, `struct pin_stat`, `struct pin_dirent`). Files opened
through requests have their own handles (not the main thread's `fs_open`
numbers); sockets are your program's sockets, usable from the main thread
too. `PIN_REQ_TIME_UTC` and `PIN_REQ_RANDOM` give the clock and hardware
random bytes. Not offered: `stores.json` writes, UDP, and programs with only
the `multiplayer` permission.

For overlapping work, use the table directly: `submit` returns a ticket,
`wait(ticket, timeout)` sleeps (0 polls), `finish(ticket, out, cap)` copies
the answer out and frees the ticket, `cancel` gives it up. A program holds
up to 16 tickets; `PIN_E_AGAIN` means finish some first.

## HTTP from a worker

libpinsys' HTTP client runs on a worker with the request transport:

```c
#include "http_worker.h"          // libs: ["pinsys"]
struct http_worker w;
http_worker_init(&w, rq, threads->clock_us);
size_t len; int status;
int err = http_worker_get(&w, "http://example.com/data.json", buf, sizeof buf, &len, &status, threads->yield);
```

Or set `req.transport = &w.t` on your own `http_req` and drive `http_poll()`
from the worker. Each would-block socket call sleeps in the kernel (20 ms at
most by default, `w.wait_us`), so the loop does not spin. **Plain http://
only**: https:// fails to connect, because libpinhttp's TLS still runs on the
main thread's ABI. The HTTP client keeps its state in globals: do all of a
program's libpinsys HTTP on one thread at a time.

## Rules

- Pointers are only read during the call: the path, host name and the bytes
  to write or send are copied when the request is posted, and the answer is
  copied into your buffer when you collect it. You may reuse buffers at once.
- Requests keep going while your program is paused (Home); the answers wait.
  The waits handle pause and quit like `yield`.
- A ticket belongs to the thread that posted it. When that worker ends, its
  tickets are dropped. When your program exits, everything is cancelled and
  the files and sockets it opened are closed.

Sample: `samples/worker-requests`. Host test: `bash tests/host/run_http_worker_test.sh`.
