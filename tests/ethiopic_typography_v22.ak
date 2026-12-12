/// AKSUM 2.2 Ethiopic Typography & UTF-8 Canvas Verification Suite
/// Verifies UTF-8 codepoint framebuffer alignment with Ge'ez fidels,
/// Ethiopic combining-mark normalization, and real FreeType2 + HarfBuzz shaping.

import "std/core";
import "std/io";
import "std/str";
import "std/fs";
import "std/gui";
import "std/test";

func main(): int {
    test_suite_begin("aksum_22_ethiopic_typography");

    // 1. UTF-8 codepoint counting & Ethiopic range checks
    var msg = "ሰላም አክሱም";
    test_eq_i("utf8_char_count", gui_utf8_char_count(msg), 8);
    test_eq_i("measure_cells", gui_measure_text_cells(msg), 8);
    test_check("is_ethiopic_se", gui_is_ethiopic_cp(0x1230));
    test_check("not_ethiopic_ascii", !gui_is_ethiopic_cp(65));

    // 2. Canonical Ethiopic NFC normalization (BOM strip + combining gemination+vowel merge)
    var bom_str = str_from_byte(0xEF) + str_from_byte(0xBB) + str_from_byte(0xBF) + "ሰላም";
    test_eq_s("nfc_bom_strip", gui_normalize_ethiopic_nfc(bom_str), "ሰላም");

    var c135f = str_from_byte(0xE1) + str_from_byte(0x8D) + str_from_byte(0x9F);
    var c135e = str_from_byte(0xE1) + str_from_byte(0x8D) + str_from_byte(0x9E);
    var nfd_seq = "ላ" + c135f + c135e;
    var nfc_seq = gui_normalize_ethiopic_nfc(nfd_seq);
    test_eq_i("nfc_merge_count", gui_utf8_char_count(nfc_seq), 2);
    test_eq_i("nfc_merge_cells", gui_measure_text_cells(nfc_seq), 1);

    // 3. Retained-mode UTF-8 codepoint canvas renders Ethiopic fidels cleanly inside box borders
    var cv = gui_canvas_new(22, 5);
    gui_draw_box(cv, 0, 0, 22, 5, "ግዕዝ");
    gui_draw_text(cv, 2, 2, msg);
    var frame = gui_render_str(cv);
    var lines = str_split(frame, "\n");
    test_check("canvas_line_count", len(lines) >= 5);
    var row0 = str_split_get(lines, 0);
    var row2 = str_split_get(lines, 2);
    test_eq_i("canvas_row0_cell_width", gui_utf8_char_count(row0), 22);
    test_eq_i("canvas_row2_cell_width", gui_utf8_char_count(row2), 22);
    test_check("canvas_row0_has_title", str_contains(row0, "+- ግዕዝ "));
    test_check("canvas_row2_has_geez", str_contains(row2, "| ሰላም አክሱም"));
    test_check("canvas_row2_right_border", str_ends_with(row2, "|"));
    gui_canvas_free(cv);

    // 4. Real FreeType2 + HarfBuzz OpenType shaping on NotoSansEthiopic-Regular.ttf
    test_check("typography_libs_available", gui_typography_available());
    var font_path = "/usr/share/fonts/truetype/noto/NotoSansEthiopic-Regular.ttf";
    test_check("noto_ethiopic_font_exists", fs_exists(font_path));

    var fh = gui_font_load(font_path, 24);
    test_check("font_load_ok", fh != 0);

    var sample = "ሰላም ዓለም ፩፪፫።";
    var sh = gui_shape_text(fh, sample);
    test_check("shape_text_ok", sh != 0);
    var gcnt = gui_shaped_count(sh);
    test_eq_i("shaped_glyph_count", gcnt, 12);

    var i = 0;
    var all_mapped = true;
    while (i < gcnt) {
        if (gui_shaped_glyph_id(sh, i) <= 0) {
            all_mapped = false;
        }
        if (gui_shaped_x_advance(sh, i) <= 0) {
            all_mapped = false;
        }
        i += 1;
    }
    test_check("all_ethiopic_glyphs_mapped_nonzero", all_mapped);
    test_eq_i("cluster_first", gui_shaped_cluster(sh, 0), 0);
    test_check("cluster_second_utf8_3bytes", gui_shaped_cluster(sh, 1) == 3);
    test_check("shaped_width_px_positive", gui_shaped_width_px(sh) > 100);

    gui_shaped_free(sh);
    gui_font_free(fh);

    test_pass("ethiopic_typography_and_shaping_verified");
    return 0;
}
