// SPDX-License-Identifier: MIT
// once.cc - std::call_once state without thread-local storage (the vendored
// c++config.h leaves _GLIBCXX_HAVE_TLS undefined, so <mutex> uses these).
// Defining __once_proxy here keeps libstdc++'s mutex.o (which uses TLS) out of the link.
#include <mutex>
#include <functional>

namespace std _GLIBCXX_VISIBILITY(default)
{
function<void()> __once_functor;

static mutex once_mutex;
static unique_lock<mutex> *once_lock;

mutex &__get_once_mutex() { return once_mutex; }

void __set_once_functor_lock_ptr(unique_lock<mutex> *ptr) { once_lock = ptr; }

extern "C" void __once_proxy()
{
    function<void()> callable = std::move(__once_functor);
    if (once_lock) {
        once_lock->unlock();
        once_lock = nullptr;
    }
    callable();
}
}
