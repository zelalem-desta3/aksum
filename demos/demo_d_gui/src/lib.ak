import "std/core";
import "std/gui";
import "std/str";

pub func render_release_panel(progress: int, modules_ok: int): str {
    var c = gui_canvas_new(54, 10);
    gui_draw_box(c, 0, 0, 54, 10, "AKSUM 3.0.1 Release Telemetry");
    gui_draw_text(c, 2, 2, "Stdlib Modules : " + int_to_str(modules_ok) + " verified");
    var disp = "Headless TUI (X11 unavailable)";
    if (gui_x11_display_available()) {
        disp = "X11 Display Active";
    }
    gui_draw_text(c, 2, 3, "Display Backend: " + disp);
    gui_draw_text(c, 2, 5, "Gate Progress (" + int_to_str(progress) + "%):");
    gui_draw_progress(c, 2, 6, 48, progress);
    gui_draw_text(c, 2, 8, "Status: READY [x86_64 + wasm32-wasi]");
    var frame = gui_render_str(c);
    gui_canvas_free(c);
    return frame;
}
