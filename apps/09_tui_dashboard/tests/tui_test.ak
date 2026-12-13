import "std/test";
import "std/gui";
import "std/rand";
import "std/str";

func main(): int {
    test_suite_begin("tuidash_unit");
    var box = tui_box("Monitor", "OK", 24);
    test_check("tui_box_has_title", str_contains(box, "Monitor"));
    var bar = tui_progress_bar("Task", 5, 10, 10);
    test_check("tui_bar_50", str_contains(bar, "50%"));

    var fb = fb_new(2, 2);
    fb_set_pixel(fb, 1, 1, 255, 0, 128);
    var ppm = fb_to_ppm(fb);
    test_check("ppm_header", str_starts_with(ppm, "P3\n2 2\n255\n"));
    fb_free(fb);
    return 0;
}
