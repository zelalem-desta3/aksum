import "std/core";
import "std/io";
import "std/sync";
import "std/time";
import "std/str";
import "std/collections";

/// Shared state block (32 bytes):
/// [0]=mutex_ptr, [8]=atomic_counter_ptr, [16]=shared_sum, [24]=work_per_thread
func is_prime(n: int): bool {
    if (n < 2) { return false; }
    if (n == 2) { return true; }
    if (n % 2 == 0) { return false; }
    var d = 3;
    while (d * d <= n) {
        if (n % d == 0) { return false; }
        d += 2;
    }
    return true;
}

func worker_fn(ctx: int): int {
    var mtx = __ak_mem_read64(ctx, 0);
    var atom = __ak_mem_read64(ctx, 8);
    var limit = __ak_mem_read64(ctx, 24);

    var local_primes = 0;
    var i = 2;
    while (i <= limit) {
        if (is_prime(i)) { local_primes += 1; }
        i += 1;
    }

    var k = 0;
    while (k < 250) {
        atomic_add(atom, 1);
        mutex_lock(mtx);
        var cur = __ak_mem_read64(ctx, 16);
        __ak_mem_write64(ctx, 16, cur + 1);
        mutex_unlock(mtx);
        k += 1;
    }
    return local_primes;
}

func main(): int {
    var threads = 4;
    var limit = 5000;
    var n = argc();
    var i = 1;
    while (i < n) {
        var a = argv(i);
        if (a == "--threads" && i + 1 < n) {
            i += 1;
            threads = str_parse_int(argv(i));
        } else if (a == "--limit" && i + 1 < n) {
            i += 1;
            limit = str_parse_int(argv(i));
        }
        i += 1;
    }
    if (threads < 1) { threads = 1; }

    var mtx = mutex_new();
    var atom = atomic_new(0);
    var ctx = __ak_alloc(32);
    __ak_mem_write64(ctx, 0, mtx);
    __ak_mem_write64(ctx, 8, atom);
    __ak_mem_write64(ctx, 16, 0);
    __ak_mem_write64(ctx, 24, limit);

    var t0 = time_monotonic_us();
    var handles = vec_new();
    var t = 0;
    while (t < threads) {
        vec_push(handles, thread_spawn(worker_fn, ctx));
        t += 1;
    }
    var prime_sum = 0;
    t = 0;
    while (t < threads) {
        prime_sum += thread_join(vec_get(handles, t));
        t += 1;
    }
    var dt = time_monotonic_us() - t0;

    var expected_ops = threads * 250;
    var atom_val = atomic_get(atom);
    var mtx_val = __ak_mem_read64(ctx, 16);

    io_println("threads=" + int_to_str(threads) +
               " atomic_ops=" + int_to_str(atom_val) +
               " mutex_ops=" + int_to_str(mtx_val) +
               " prime_sum=" + int_to_str(prime_sum) +
               " elapsed_us=" + int_to_str(dt));

    vec_free(handles);
    mutex_free(mtx);
    atomic_free(atom);
    __ak_free(ctx);

    if (atom_val != expected_ops || mtx_val != expected_ops) {
        io_eprintln("error: synchronization mismatch!");
        return 1;
    }
    return 0;
}
