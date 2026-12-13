import "std/io";
import "std/gui";
import "std/rand";
import "std/fs";
import "std/log";
import "std/str";

func main(): int {
    var rng = rng_new(42);
    var cpu = rng_range(rng, 25, 85);
    var mem = rng_range(rng, 40, 90);

    var metrics = tui_progress_bar("CPU ", cpu, 100, 16) + "\n" +
                  tui_progress_bar("MEM ", mem, 100, 16);
    io_println(tui_box("AKSUM System Monitor", metrics, 42));

    var fb = fb_new(4, 4);
    fb_fill_rect(fb, 0, 0, 2, 2, 20, 180, 90);
    fb_fill_rect(fb, 2, 2, 2, 2, 240, 190, 40);
    var ppm = fb_to_ppm(fb);
    io_println("PPM bytes=" + int_to_str(__ak_str_byte_len(ppm)));
    log_info("Dashboard frame rendered");

    fb_free(fb);
    rng_free(rng);
    return 0;
}
