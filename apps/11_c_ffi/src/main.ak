/// AKSUM binary calling libc.so.6 and libm.so.6 directly via `extern "C"`.
import "std/io";

extern "C" {
    func printf(fmt: *u8, ...) -> i32;
    func fflush(f: *void) -> i32;
    func sqrt(x: f64) -> f64;
    func cos(x: f64) -> f64;
}

@repr(C)
struct PointC {
    x: i64,
    y: i64,
}

func main() -> i32 {
    var pt = PointC { x: 3, y: 4 };
    unsafe {
        var r = sqrt((pt.x * pt.x + pt.y * pt.y) as f64);
        var c = cos(0.0);
        printf("FFI sqrt(3^2+4^2)=%.1f cos(0)=%.1f\n" as *u8, r, c);
        fflush(0 as *void);
        if r > 4.99 && r < 5.01 && c > 0.99 && c < 1.01 {
            return 0;
        }
    }
    return 1;
}
