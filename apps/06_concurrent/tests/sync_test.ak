import "std/test";
import "std/sync";

func worker_add(arg: int): int {
    var i = 0;
    while (i < 100) {
        atomic_add(arg, 2);
        i += 1;
    }
    return 1;
}

func main(): int {
    test_suite_begin("concurrent_unit");
    var a = atomic_new(0);
    var t1 = thread_spawn(worker_add, a);
    var t2 = thread_spawn(worker_add, a);
    test_eq_i("join 1", thread_join(t1), 1);
    test_eq_i("join 2", thread_join(t2), 1);
    test_eq_i("atomic total", atomic_get(a), 400);
    atomic_free(a);
    return 0;
}
