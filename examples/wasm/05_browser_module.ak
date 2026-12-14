// Example 05: Standalone Browser WebAssembly Module (--target wasm32)
// Compiles with ZERO imports for WebAssembly.instantiate / instantiateStreaming in browsers.

@export("step_particle")
func step_particle(pos: f64, vel: f64, dt: f64) -> f64 {
    return pos + vel * dt
}

@export("mix_color")
func mix_color(c1: i32, c2: i32, t256: i32) -> i32 {
    var inv: i32 = 256 - t256;
    return (c1 * inv + c2 * t256) / 256
}

@export("calc_checksum")
func calc_checksum(seed: i64, rounds: i32) -> i64 {
    var acc: i64 = seed;
    var i: i32 = 0;
    while i < rounds {
        acc = (acc * 31 + (i as i64) + 7) % 1000000007;
        i = i + 1;
    }
    return acc
}

@export("lerp_f64")
func lerp_f64(a: f64, b: f64, t: f64) -> f64 {
    return a + (b - a) * t
}

func main() -> i32 {
    var p: f64 = step_particle(10.0, 2.5, 4.0);
    var m: i32 = mix_color(100, 200, 128);
    var c: i64 = calc_checksum(17, 5);
    var l: f64 = lerp_f64(0.0, 50.0, 0.25);
    println("particle=", p, "mix=", m, "checksum=", c, "lerp=", l);
    if p != 20.0 || m != 150 || l != 12.5 { return 1 }
    return 0
}
