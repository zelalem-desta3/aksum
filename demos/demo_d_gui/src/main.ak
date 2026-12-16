import "std/core";
import "std/io";
import "std/gui";
import "./lib.ak";

func main(): int {
    var frame = render_release_panel(85, 24);
    io_print(frame);
    if (!gui_x11_display_available()) {
        io_println("Note: X11 DISPLAY not set; skipped live X11 window creation (headless verified).");
    }
    return 0;
}
