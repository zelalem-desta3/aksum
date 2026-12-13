import "std/io";
import "std/gui";
import "std/rand";
import "std/fs";
import "std/log";
import "std/str";

func main(): int {
    var rng = rand_new(42);
    var cpu = rand_range(rng, 25, 85);
    var mem = rand_range(rng, 40, 90);

    var canvas = gui_canvas_new(42, 6);
    gui_draw_box(canvas, 0, 0, 42, 6, "AKSUM System Monitor");
    gui_draw_text(canvas, 2, 2, "CPU:");
    gui_draw_progress(canvas, 7, 2, 20, cpu);
    gui_draw_text(canvas, 2, 3, "MEM:");
    gui_draw_progress(canvas, 7, 3, 20, mem);
    var frame = gui_render_str(canvas);
    io_println(frame);
    io_println("Canvas bytes=" + int_to_str(__ak_str_byte_len(frame)));
    log_info("tui", "Dashboard frame rendered");

    gui_canvas_free(canvas);
    rand_free(rng);
    return 0;
}
