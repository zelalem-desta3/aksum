import "std/core";
import "std/io";
import "std/str";
import "std/gui";
import "std/arena";
import "std/time";

func render_dashboard(progress: int, alloc_bytes: int): str {
    var c = gui_canvas_new(46, 11);
    gui_draw_box(c, 0, 0, 46, 11, "AKSUM 2.0 System Monitor");
    gui_draw_text(c, 2, 2, "Target  : x86_64-linux ELF64");
    gui_draw_text(c, 2, 3, "Arena   : " + int_to_str(alloc_bytes) + " bytes active");
    var disp = "Headless TUI";
    if (gui_x11_display_available()) { disp = "X11"; }
    gui_draw_text(c, 2, 4, "Display : " + disp);
    gui_draw_text(c, 2, 6, "Build Progress (" + int_to_str(progress) + "%):");
    gui_draw_progress(c, 2, 7, 42, progress);
    gui_draw_text(c, 2, 9, "[q] Quit  [r] Refresh");
    var frame = gui_render_str(c);
    gui_canvas_free(c);
    return frame;
}

func main(): int {
    var ar = arena_new(256);
    arena_alloc(ar, 128);
    var frame = render_dashboard(75, arena_used(ar));
    io_print(frame);
    arena_free(ar);
    return 0;
}
