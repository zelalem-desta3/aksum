import "std/test";
import "std/gui";
import "std/rand";
import "std/str";

func main(): int {
    test_suite_begin("tuidash_unit");
    var c = gui_canvas_new(24, 5);
    gui_draw_box(c, 0, 0, 24, 5, "Monitor");
    gui_draw_progress(c, 2, 2, 16, 50);
    var rendered = gui_render_str(c);
    test_check("tui_box_has_title", str_contains(rendered, "Monitor"));
    test_check("tui_bar_50", str_contains(rendered, "[#######.......]"));
    gui_canvas_free(c);
    return 0;
}
