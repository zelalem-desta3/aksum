import "std/test";
import "std/str";
import "std/gui";
import "../src/lib.ak";

func main(): int {
    test_suite_begin("demo_d_gui");
    var frame = render_release_panel(60, 24);
    test_check("has_header", str_contains(frame, "AKSUM 3.0.1 Release Telemetry"));
    test_check("has_modules", str_contains(frame, "24 verified"));
    test_check("has_bar", str_contains(frame, "Gate Progress (60%)") && str_contains(frame, "[###########################"));
    var _has_x11 = gui_x11_display_available();
    return 0;
}
