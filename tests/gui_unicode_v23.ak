/// AKSUM 2.3 Unicode Normalization/Width/Bidi, 2D Pixel Framebuffer,
/// FreeType2 Glyph Rasterization, PPM Export, and Retained Widget Dispatch Suite.

import "std/core";
import "std/io";
import "std/str";
import "std/fs";
import "std/gui";
import "std/process";
import "std/test";

func main(): int {
    test_suite_begin("aksum_23_unicode_pixel_gui");

    // 1. General Unicode width, Bidi base direction, and canonical NFC composition
    test_eq_i("cp_width_combining", gui_cp_width(0x0301), 0);
    test_eq_i("cp_width_ethiopic", gui_cp_width(0x1230), 1);
    test_eq_i("cp_width_cjk", gui_cp_width(0x4E2D), 2);
    test_eq_i("bidi_ltr_ethiopic", gui_bidi_base_dir("ሰላም"), 0);
    test_eq_i("bidi_rtl_arabic", gui_bidi_base_dir("مرحبا"), 1);
    test_eq_i("bidi_neutral_nums", gui_bidi_base_dir("12345"), 2);

    var decomposed_e = "caf" + "e" + str_from_byte(0xCC) + str_from_byte(0x81); /* cafe + U+0301 */
    var composed_e = gui_normalize_nfc(decomposed_e);
    test_eq_i("nfc_latin_composed_chars", gui_utf8_char_count(composed_e), 4);
    test_eq_i("nfc_latin_measured_cells", gui_measure_text_cells(composed_e), 4);

    // 2. Real 2D RGBA pixel framebuffer + FreeType2 bitmap rasterization of Ethiopic glyphs
    var noto = "/usr/share/fonts/truetype/noto/NotoSansEthiopic-Regular.ttf";
    test_check("noto_font_present", fs_exists(noto));
    var fh = gui_font_load(noto, 28);
    test_check("font_loaded", fh != 0);

    var bg = gui_rgba(16, 20, 28, 255);
    var fg = gui_rgba(240, 245, 255, 255);
    var accent = gui_rgba(70, 140, 255, 255);
    var panel_bg = gui_rgba(28, 36, 52, 255);

    var ui = gui_ui_new(bg);
    var p_id = gui_ui_add_panel(ui, 10, 10, 300, 120, "አክሱም UI", fg, panel_bg);
    var l_id = gui_ui_add_label(ui, 24, 52, "ሰላም አክሱም", fg);
    var b_id = gui_ui_add_button(ui, 24, 82, 140, 36, "ቀጥል", fg, accent);
    test_check("widget_ids_ordered", p_id == 1 && l_id == 2 && b_id == 3);

    // Retained hit-test and click dispatch
    test_eq_i("hit_test_panel_area", gui_ui_hit_test(ui, 250, 40), p_id);
    test_eq_i("hit_test_button", gui_ui_hit_test(ui, 60, 95), b_id);
    test_eq_i("hit_test_outside", gui_ui_hit_test(ui, 2, 2), 0);
    test_eq_i("dispatch_click_btn", gui_ui_dispatch_click(ui, 60, 95), b_id);
    test_eq_i("dispatch_click_btn_2", gui_ui_dispatch_click(ui, 65, 100), b_id);
    test_eq_i("btn_click_count", gui_ui_widget_clicks(ui, b_id), 2);

    var fb = gui_fb_new(320, 140);
    test_check("fb_dims", gui_fb_width(fb) == 320 && gui_fb_height(fb) == 140);
    gui_ui_render_fb(ui, fb, fh);

    // Verify rendered widget rectangles + non-zero Ethiopic glyph pixels
    var px_corner = gui_fb_get_px(fb, 2, 2);
    test_eq_i("fb_bg_corner", px_corner, bg);
    var px_panel_border = gui_fb_get_px(fb, 10, 10);
    test_eq_i("fb_panel_border", px_panel_border, fg);
    var nz = gui_fb_nonzero_pixels(fb, bg);
    test_check("fb_nonzero_pixels_rendered", nz > 10000);
    var csum = gui_fb_checksum(fb);
    test_check("fb_checksum_nonzero", csum != 0);

    // Separate Ethiopic rasterization check directly onto blank bg framebuffer
    var fb_txt = gui_fb_new(220, 64);
    gui_fb_clear(fb_txt, bg);
    var adv_px = gui_fb_draw_text(fb_txt, fh, 12, 42, "ሰላም ዓለም", fg);
    test_check("ft_draw_text_advance_positive", adv_px > 60);
    var glyph_px = gui_fb_nonzero_pixels(fb_txt, bg);
    test_check("ft_rasterized_ethiopic_pixels", glyph_px > 150);

    var ppm_path = "/tmp/aksum_gui_" + int_to_str(getpid()) + ".ppm";
    test_check("fb_save_ppm", gui_fb_save_ppm(fb, ppm_path));
    test_eq_i("ppm_exact_byte_size", fs_file_size(ppm_path), 15 + 320 * 140 * 3);
    var raw_ppm = fs_read_text(ppm_path);
    test_check("ppm_header_p6", str_starts_with(raw_ppm, "P6\n320 140\n255\n"));
    fs_remove(ppm_path);

    gui_fb_free(fb_txt);
    gui_fb_free(fb);
    gui_ui_free(ui);
    gui_font_free(fh);

    test_pass("unicode_pixel_gui_v23_verified");
    return 0;
}
