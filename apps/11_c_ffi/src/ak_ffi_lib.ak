/// AKSUM 2.0 shared library exported to C (`--shared --emit-header`).

@repr(C)
struct Vec2C {
    x: f64,
    y: f64,
}

@export
func ak_vec2_dot(a: *Vec2C, b: *Vec2C) -> f64 {
    unsafe {
        return a.x * b.x + a.y * b.y;
    }
}

@export("ak_clamp_i64")
func clamp_i64(v: i64, lo: i64, hi: i64) -> i64 {
    if v < lo { return lo; }
    if v > hi { return hi; }
    return v;
}
