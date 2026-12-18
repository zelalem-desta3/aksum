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

    var bg = gui_rgba(12, 18, 28, 255);
    var fb = gui_fb_new(160, 80);
    test_check("fb_new_ok", fb != 0);
    var ui = gui_ui_new(bg);
    var p = gui_ui_add_panel(ui, 8, 8, 144, 64, "Panel", gui_rgba(80, 120, 180, 255), gui_rgba(24, 34, 52, 255));
    test_eq_i("panel_id_1", p, 1);
    var b = gui_ui_add_button(ui, 24, 24, 88, 28, "Run", gui_rgba(255, 255, 255, 255), gui_rgba(40, 90, 160, 255));
    gui_ui_render_fb(ui, fb, 0);
    test_eq_i("ui_hit_btn", gui_ui_hit_test(ui, 40, 36), b);
    test_eq_i("ui_dispatch_btn", gui_ui_dispatch_click(ui, 40, 36), b);
    test_eq_i("ui_clicks_1", gui_ui_widget_clicks(ui, b), 1);
    test_check("fb_has_rendered_pixels", gui_fb_nonzero_pixels(fb, bg) > 0);
    gui_ui_free(ui);
    gui_fb_free(fb);
    return 0;
}
