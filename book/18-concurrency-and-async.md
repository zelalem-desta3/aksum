# Chapter 18 — Threads, Synchronization, Channels, and Async Work

**Edition basis:** lib/std/sync.ak and lib/std/async.ak in the current repository.

Concurrency is not simply “run two functions at once.” It is a set of contracts about shared state, ordering, cancellation, blocking, and resource lifetime. AKSUM's current sync module builds higher-level primitives from runtime thread helpers, atomic operations, Linux futex syscalls, mutexes, condition variables, and heap-allocated queues.

## 18.1 Threads

The sync module exposes:

~~~aksum
thread_spawn(fn_ptr: int, arg: int) -> int
thread_join(handle: int) -> int
~~~

thread_spawn delegates to the runtime thread-spawn helper. It accepts a function pointer represented as an integer and an integer argument. thread_join waits for the handle and returns the runtime's join result.

This is a low-level interface. The caller must ensure that the function pointer has the expected calling convention and that the argument remains valid for the entire worker lifetime. Do not pass the address of a local object that goes out of scope before the worker has finished.

A thread handle is a resource. Join every thread that must complete before the parent program releases its shared state.

## 18.2 Atomic values

The module wraps runtime atomic operations:

| Function | Purpose |
|---|---|
| atomic_new(init_val) | Allocate and initialize an atomic integer |
| atomic_get(a) | Atomic load |
| atomic_set(a, val) | Atomic store |
| atomic_add(a, delta) | Atomic fetch/add helper |
| atomic_cas(a, expected, desired) | Compare-and-swap; returns bool |
| atomic_free(a) | Release the allocated cell |

The API uses integer values. It is not a general atomic container for arbitrary structures.

An atomic variable is useful when one value must be read or updated without a mutex. It does not make unrelated memory accesses safe. If a data structure has several fields that must change together, protect the whole invariant with a lock or another synchronization protocol.

## 18.3 Mutexes

The current mutex is futex-backed. Its state uses three values:

- 0: unlocked.
- 1: locked without contention.
- 2: locked with contention.

The public functions are mutex_new, mutex_lock, mutex_unlock, and mutex_free.

~~~aksum
var lock = mutex_new();
mutex_lock(lock);
// Access the shared invariant here.
mutex_unlock(lock);
mutex_free(lock);
~~~

The code uses atomic compare-and-swap and Linux futex wait/wake syscalls. The lock protects the critical section only if every competing access follows the same locking protocol.

Do not free a mutex while another thread may still hold it or wait on it. Do not call a blocking operation while holding a lock unless the lock-order and shutdown behavior have been designed deliberately.

## 18.4 Condition variables

The condition-variable API includes condvar_new, condvar_wait, condvar_signal, condvar_broadcast, condvar_wait_timeout_ms, and condvar_free.

The implementation uses an atomic sequence counter and futex operations. A waiting thread captures the sequence, unlocks the mutex, waits, and then reacquires the mutex.

Always use a condition variable with a predicate protected by the same mutex. Wait in a loop:

~~~aksum
mutex_lock(lock);
while (!work_is_ready) {
    condvar_wait(condition, lock);
}
// The predicate is true while the lock is held.
mutex_unlock(lock);
~~~

The loop is essential because a wake-up is not proof that the condition is still true. Another thread may consume the work before the awakened thread reacquires the lock.

## 18.5 Read/write locks

The module provides rwlock_new, rwlock_rlock, rwlock_runlock, rwlock_wlock, rwlock_wunlock, and rwlock_free.

The current implementation allows readers while no writer is active. A writer waits until there are no readers and no active writer. The state is protected by an internal mutex and condition variable.

Use a read lock when several threads need to inspect a shared structure without mutating it. Use a write lock when a thread must update the structure. Keep the protected region short and release the lock on every exit path.

The source does not establish a fairness guarantee between waiting readers and writers. Do not promise starvation freedom unless a test or implementation change proves it.

## 18.6 Wait groups

A wait group stores a counter. Its API is:

- wg_new
- wg_add
- wg_done
- wg_wait
- wg_free

The parent increments the count before launching work. Each worker decrements it when finished. wg_wait blocks until the count reaches zero.

The counter must be balanced. Calling wg_done more times than the number of outstanding tasks is a logic error; the current implementation clamps a negative count back to zero, which can hide a caller bug rather than diagnose it.

## 18.7 Bounded multi-producer, multi-consumer channels

The channel implementation is a bounded ring buffer with a mutex and two condition variables. The source describes it as an MPMC channel.

~~~aksum
var messages = chan_new(16);
~~~

The requested capacity is clamped to at least one. Each slot stores an 8-byte integer-sized value.

The blocking API:

| Function | Behavior |
|---|---|
| chan_send(ch, value) | Wait while full; return false if the channel is closed |
| chan_recv(ch) | Wait while empty and open; return a value |
| chan_close(ch) | Mark closed and wake blocked senders/receivers |
| chan_len(ch) | Return the current queue length |
| chan_free(ch) | Free the queue and synchronization objects |

The non-blocking API:

| Function | Behavior |
|---|---|
| chan_try_send(ch, value) | Return false if full or closed |
| chan_try_recv(ch, out_ptr) | Return false if empty; otherwise write the value and return true |
| chan_recv_timeout_ms(ch, timeout, out_ptr) | Wait up to a bounded time and return success/failure |

### Important zero-value ambiguity

chan_recv returns an integer. When the channel is closed and empty, the implementation returns zero. Zero is also a valid integer payload. Therefore, chan_recv alone cannot distinguish “received a zero value” from “closed and empty.”

Use chan_try_recv or chan_recv_timeout_ms with an output pointer and boolean result when that distinction matters. This is a concrete API detail that should be preserved in application code.

### Channel ownership

The channel stores integer-sized values, not arbitrary owned objects. If an integer represents a pointer, define who owns the pointed-to allocation and when it may be freed. Do not free the channel while producers or consumers may still be blocked inside it.

## 18.8 Thread pools

The thread pool stores a bounded/growing job queue, worker thread handles, synchronization objects, active-job count, and a shutdown flag.

Its public API includes:

- pool_new(num_threads)
- pool_submit(pool, callback, argument)
- pool_wait(pool)
- pool_shutdown(pool)

A callback has the type fn(i64) -> i64. pool_submit stores a callback and integer argument as a job. Workers wait on a condition variable, remove jobs from the queue, execute callbacks, and update the active-job count.

pool_wait blocks until both queued and active work reaches zero. pool_shutdown sets the stop flag, broadcasts to workers, joins each worker, and frees the pool's internal allocations.

A reliable shutdown order is:

1. Stop accepting new jobs at the application level.
2. Submit any final required work.
3. Call pool_wait.
4. Call pool_shutdown.
5. Release the data structures referenced by completed jobs.

Do not free callback data while a queued job may still use it.

## 18.9 Cancellation tokens

The sync module includes a cancellation-token API:

- cancel_token_new
- cancel_token_cancel
- cancel_token_is_cancelled
- cancel_token_free

A cancellation token communicates a cooperative stop request. It does not forcibly terminate a worker. Long-running tasks must periodically check the token and return through their normal cleanup path.

Use cancellation to make shutdown predictable. Avoid forcefully killing threads that may hold locks or own resources.

## 18.10 Async I/O is not the same as threads

The async module is based on an epoll event loop. It uses non-blocking sockets and buffers incoming bytes. The sync module uses OS threads and blocking synchronization primitives.

Use an event loop when many socket connections spend most of their time waiting for I/O. Use threads or a thread pool when independent CPU work or blocking tasks need parallel execution. A hybrid system can use both, but its ownership and shutdown model must be explicit.

The current async_connect helper creates the TCP connection through the net module before wrapping it as a non-blocking connection. Do not assume connection establishment itself is fully asynchronous.

## 18.11 Concurrency failure modes

Common errors include:

- Data races caused by unprotected shared state.
- Deadlocks from inconsistent lock ordering.
- Lost wake-ups from incorrect condition-variable predicates.
- Use-after-free when a worker retains a pointer after its owner releases it.
- Queue shutdown while producers are still submitting.
- Channel close while consumers assume more values will arrive.
- Thread-pool shutdown before queued work has completed.
- Starvation under an unfair lock.
- Unbounded memory growth from unbounded job submission.
- Blocking I/O inside a latency-sensitive event loop.

For every shared resource, write down its owner, access protocol, shutdown rule, and cleanup point.

## 18.12 Concurrency testing

A useful test suite should cover:

1. One worker and one job.
2. Several workers and many jobs.
3. Empty and full channels.
4. Channel close while a sender is blocked.
5. Channel close while a receiver is blocked.
6. Timeout expiry.
7. Wait group count reaching zero.
8. Thread-pool shutdown with no jobs.
9. Thread-pool shutdown after all jobs complete.
10. Cancellation before and during a long-running task.
11. Repeated create/use/free cycles.
12. Stress runs under sanitizers where supported.

Concurrency tests should use bounded timeouts and report enough information to diagnose a hang. A test that can wait forever is itself a reliability problem.

### Implementation files for this chapter

- lib/std/sync.ak — threads, atomics, mutexes, condition variables, rwlocks, wait groups, channels, cancellation, and thread pool.
- lib/std/async.ak — Linux epoll event loop and non-blocking TCP.
- c-compiler/runtime/runtime.c — thread and atomic runtime helpers.
- c-compiler/tests/test_compiler.c — compiler and runtime regression tests.
