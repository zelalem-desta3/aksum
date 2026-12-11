/// AKSUM 2.1 Concurrency Stress & Memory Diagnostics Verification Test

import "std/core";
import "std/io";
import "std/sync";
import "std/test";
import "std/collections";

// 1. Contended futex mutex + atomics stress (4 threads x 1500 iters)
func mtx_worker(ctx: int): int {
    var mtx = __ak_mem_read64(ctx, 0);
    var atom = __ak_mem_read64(ctx, 8);
    var i = 0;
    while (i < 1500) {
        atomic_add(atom, 1);
        mutex_lock(mtx);
        var v = __ak_mem_read64(ctx, 16);
        __ak_mem_write64(ctx, 16, v + 1);
        mutex_unlock(mtx);
        i += 1;
    }
    return 1500;
}

// 2. Bounded MPMC Channel producers & consumers
func mpmc_producer(ctx: int): int {
    var ch = __ak_mem_read64(ctx, 0);
    var start = __ak_mem_read64(ctx, 8);
    var count = __ak_mem_read64(ctx, 16);
    var i = 0;
    while (i < count) {
        if (!chan_send(ch, start + i)) { break; }
        i += 1;
    }
    return i;
}

func mpmc_consumer(ctx: int): int {
    var ch = __ak_mem_read64(ctx, 0);
    var sum_atom = __ak_mem_read64(ctx, 8);
    var recv_atom = __ak_mem_read64(ctx, 16);
    var local = 0;
    while (true) {
        var box = __ak_alloc(8);
        var ok = chan_recv_timeout_ms(ch, 500, box);
        var v = __ak_mem_read64(box, 0);
        __ak_free(box);
        if (!ok) { break; }
        local += 1;
        atomic_add(sum_atom, v);
        atomic_add(recv_atom, 1);
    }
    return local;
}

// 3. Cancellation token worker
func cancel_worker(ctx: int): int {
    var tok = __ak_mem_read64(ctx, 0);
    var iters = __ak_mem_read64(ctx, 8);
    while (!cancel_token_is_cancelled(tok)) {
        atomic_add(iters, 1);
        __ak_syscall6(35, __ak_alloc_sleep_dummy(1), 0, 0, 0, 0, 0);
    }
    return 77;
}

func __ak_alloc_sleep_dummy(ms: int): int {
    // Wait briefly via 1ms futex timeout on thread-local stack/heap slot
    var slot = atomic_new(0);
    var ts = __ak_alloc(16);
    __ak_mem_write64(ts, 0, 0);
    __ak_mem_write64(ts, 8, ms * 1000000);
    __ak_syscall6(202, slot, 0, 0, ts, 0, 0);
    __ak_free(ts);
    atomic_free(slot);
    return 0;
}

func sleep_ms(ms: int): void {
    __ak_alloc_sleep_dummy(ms);
}

func cancel_loop_worker(ctx: int): int {
    var tok = __ak_mem_read64(ctx, 0);
    var iters = __ak_mem_read64(ctx, 8);
    while (!cancel_token_is_cancelled(tok)) {
        atomic_add(iters, 1);
        sleep_ms(1);
    }
    return 77;
}

// 4. RwLock workers
func rw_reader(ctx: int): int {
    var rw = __ak_mem_read64(ctx, 0);
    var shared_val_ptr = __ak_mem_read64(ctx, 8);
    var i = 0;
    var ok_cnt = 0;
    while (i < 100) {
        rwlock_rlock(rw);
        var a = __ak_mem_read64(shared_val_ptr, 0);
        var b = __ak_mem_read64(shared_val_ptr, 8);
        if (a * 2 == b) { ok_cnt += 1; }
        rwlock_runlock(rw);
        i += 1;
    }
    return ok_cnt;
}

func rw_writer(ctx: int): int {
    var rw = __ak_mem_read64(ctx, 0);
    var shared_val_ptr = __ak_mem_read64(ctx, 8);
    var i = 1;
    while (i <= 50) {
        rwlock_wlock(rw);
        __ak_mem_write64(shared_val_ptr, 0, i);
        __ak_mem_write64(shared_val_ptr, 8, i * 2);
        rwlock_wunlock(rw);
        i += 1;
    }
    return 50;
}

// 5. WaitGroup worker
func wg_worker(ctx: int): int {
    var wg = __ak_mem_read64(ctx, 0);
    var sum_atom = __ak_mem_read64(ctx, 8);
    atomic_add(sum_atom, 10);
    wg_done(wg);
    return 1;
}

func main(): int {
    test_suite_begin("AKSUM 2.1 Concurrency & Diagnostics Stress");

    var live0 = mem_live_bytes();
    var allocs0 = mem_alloc_count();
    var p = __ak_alloc(256);
    var live1 = mem_live_bytes();
    test_check("mem_live_bytes_increases_on_alloc", live1 >= live0 + 256 && mem_alloc_count() > allocs0);
    __ak_free(p);
    test_check("mem_free_restores_live_bytes", mem_live_bytes() == live0 && mem_peak_bytes() >= live1 && mem_free_count() > 0);

    // 1. Contended futex mutex + atomic_add + atomic_cas
    var mtx = mutex_new();
    var atom = atomic_new(0);
    var ctx = __ak_alloc(24);
    __ak_mem_write64(ctx, 0, mtx);
    __ak_mem_write64(ctx, 8, atom);
    __ak_mem_write64(ctx, 16, 0);
    var ths = vec_new();
    var t = 0;
    while (t < 4) {
        vec_push(ths, thread_spawn(mtx_worker, ctx));
        t += 1;
    }
    var joined_sum = 0;
    t = 0;
    while (t < 4) {
        joined_sum += thread_join(vec_get(ths, t));
        t += 1;
    }
    test_check("contended_mutex_and_atomics",
               joined_sum == 6000 && atomic_get(atom) == 6000 && __ak_mem_read64(ctx, 16) == 6000);
    vec_free(ths);
    mutex_free(mtx);
    atomic_free(atom);
    __ak_free(ctx);

    // 2. Non-blocking try_send/try_recv + recv_timeout_ms + MPMC
    var ch = chan_new(4);
    var out_box = __ak_alloc(8);
    test_check("chan_try_recv_empty_false", !chan_try_recv(ch, out_box));
    test_check("chan_recv_timeout_expires_false", !chan_recv_timeout_ms(ch, 15, out_box));
    test_check("chan_try_send_fills_cap",
               chan_try_send(ch, 10) && chan_try_send(ch, 20) &&
               chan_try_send(ch, 30) && chan_try_send(ch, 40) &&
               !chan_try_send(ch, 50));
    var got_ok = chan_try_recv(ch, out_box);
    test_check("chan_try_recv_pops_fifo", got_ok && __ak_mem_read64(out_box, 0) == 10);
    // Drain remaining 3
    test_eq_i("chan_drain_1", chan_recv(ch), 20);
    test_eq_i("chan_drain_2", chan_recv(ch), 30);
    test_eq_i("chan_drain_3", chan_recv(ch), 40);
    __ak_free(out_box);

    // MPMC: 2 producers x 100 items (1..200), 2 consumers
    var pctx1 = __ak_alloc(24);
    __ak_mem_write64(pctx1, 0, ch); __ak_mem_write64(pctx1, 8, 1); __ak_mem_write64(pctx1, 16, 100);
    var pctx2 = __ak_alloc(24);
    __ak_mem_write64(pctx2, 0, ch); __ak_mem_write64(pctx2, 8, 101); __ak_mem_write64(pctx2, 16, 100);
    var sum_atom = atomic_new(0);
    var recv_atom = atomic_new(0);
    var cctx = __ak_alloc(24);
    __ak_mem_write64(cctx, 0, ch); __ak_mem_write64(cctx, 8, sum_atom); __ak_mem_write64(cctx, 16, recv_atom);

    var p1 = thread_spawn(mpmc_producer, pctx1);
    var p2 = thread_spawn(mpmc_producer, pctx2);
    var c1 = thread_spawn(mpmc_consumer, cctx);
    var c2 = thread_spawn(mpmc_consumer, cctx);
    thread_join(p1);
    thread_join(p2);
    // Wait until all 200 items drained before closing
    while (atomic_get(recv_atom) < 200) {
        sleep_ms(2);
    }
    chan_close(ch);
    thread_join(c1);
    thread_join(c2);
    // Sum 1..200 = 20100
    test_check("mpmc_chan_exact_sum", atomic_get(recv_atom) == 200 && atomic_get(sum_atom) == 20100);
    __ak_free(pctx1); __ak_free(pctx2); __ak_free(cctx);
    atomic_free(sum_atom); atomic_free(recv_atom);
    chan_free(ch);

    // 3. Condvar timeout & Cancellation token
    var cmtx = mutex_new();
    var cv = condvar_new();
    mutex_lock(cmtx);
    var timed_res = condvar_wait_timeout_ms(cv, cmtx, 15);
    mutex_unlock(cmtx);
    test_check("condvar_wait_timeout_returns_false", !timed_res);
    condvar_free(cv);
    mutex_free(cmtx);

    var tok = cancel_token_new();
    var citers = atomic_new(0);
    var ct_ctx = __ak_alloc(16);
    __ak_mem_write64(ct_ctx, 0, tok);
    __ak_mem_write64(ct_ctx, 8, citers);
    var cth = thread_spawn(cancel_loop_worker, ct_ctx);
    while (atomic_get(citers) < 3) { sleep_ms(1); }
    cancel_token_cancel(tok);
    var cret = thread_join(cth);
    test_check("cancel_token_stops_worker", cret == 77 && cancel_token_is_cancelled(tok));
    __ak_free(ct_ctx);
    atomic_free(citers);
    cancel_token_free(tok);

    // 4. RwLock invariant across readers & writer
    var rw = rwlock_new();
    var pair = __ak_alloc(16);
    __ak_mem_write64(pair, 0, 0);
    __ak_mem_write64(pair, 8, 0);
    var rwctx = __ak_alloc(16);
    __ak_mem_write64(rwctx, 0, rw);
    __ak_mem_write64(rwctx, 8, pair);
    var rw_w = thread_spawn(rw_writer, rwctx);
    var rw_r1 = thread_spawn(rw_reader, rwctx);
    var rw_r2 = thread_spawn(rw_reader, rwctx);
    thread_join(rw_w);
    var ok1 = thread_join(rw_r1);
    var ok2 = thread_join(rw_r2);
    test_check("rwlock_consistent_reads", ok1 == 100 && ok2 == 100);
    __ak_free(rwctx); __ak_free(pair); rwlock_free(rw);

    // 5. WaitGroup
    var wg = wg_new();
    var wsum = atomic_new(0);
    var wctx = __ak_alloc(16);
    __ak_mem_write64(wctx, 0, wg);
    __ak_mem_write64(wctx, 8, wsum);
    wg_add(wg, 4);
    var w1 = thread_spawn(wg_worker, wctx);
    var w2 = thread_spawn(wg_worker, wctx);
    var w3 = thread_spawn(wg_worker, wctx);
    var w4 = thread_spawn(wg_worker, wctx);
    wg_wait(wg);
    test_eq_i("waitgroup_waits_all", atomic_get(wsum), 40);
    thread_join(w1); thread_join(w2); thread_join(w3); thread_join(w4);
    __ak_free(wctx); atomic_free(wsum); wg_free(wg);

    // 6. ThreadPool with closures
    var pool = pool_new(3);
    var psum = atomic_new(0);
    var j = 1;
    while (j <= 20) {
        pool_submit(pool, |val: i64|: i64 {
            atomic_add(psum, val);
            return val;
        }, j);
        j += 1;
    }
    pool_wait(pool);
    // sum 1..20 = 210
    test_eq_i("threadpool_closure_jobs", atomic_get(psum), 210);
    pool_shutdown(pool);
    atomic_free(psum);

    return 0;
}
