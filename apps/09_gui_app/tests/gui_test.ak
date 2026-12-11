import "std/test";
import "std/gui";
import "std/str";

func main(): int {
    test_suite_begin("gui_app_unit");
    var c = gui_canvas_new(34, 8);
    gui_draw_box(c, 0, 0, 34, 8, "Monitor");
    gui_draw_text(c, 2, 2, "CPU: 40%");
    gui_draw_progress(c, 2, 4, 22, 40);
    var out = gui_render_str(c);
    test_check("has_title", str_contains(out, "Monitor"));
    test_check("has_text", str_contains(out, "CPU: 40%"));
    test_check("has_bar", str_contains(out, "[########............]"));
    gui_canvas_free(c);
    return 0;
}
