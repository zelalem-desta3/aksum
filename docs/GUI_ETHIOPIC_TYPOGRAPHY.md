# Ethiopic / Ge'ez Typography & UTF-8 GUI (`lib/std/gui.ak`)

## UTF-8 Codepoint Framebuffer & Ethiopic Helpers

`lib/std/gui.ak` upgrades the retained-mode TUI framebuffer from 1-byte-per-cell ASCII storage to **8-byte (64-bit) Unicode codepoint cells** (`w * h * 8` bytes):

- `gui_draw_text(c, x, y, text)`: Strictly decodes UTF-8 multi-byte sequences (1–4 bytes) into Unicode scalar values, advances 1 terminal cell per non-combining character (so 3-byte Ge'ez fidels like `ሰላም` occupy 3 columns rather than 9 bytes), and aligns cleanly inside `gui_draw_box` borders.
- `gui_render_str(c)`: UTF-8-encodes each cell back into a valid UTF-8 frame string.
- `gui_utf8_char_count(s)`, `gui_measure_text_cells(s)`, `gui_is_ethiopic_cp(cp)`, `gui_is_combining_cp(cp)`.
- `gui_normalize_ethiopic_nfc(s)`: Strips UTF-8 BOM, validates codepoints, and canonicalizes Ethiopic combining gemination/vowel marks (`U+135F` + `U+135E` -> `U+135D`).

## Native FreeType2 + HarfBuzz OpenType Text Shaping

`std/gui.ak` loads `libfreetype.so.6` and `libharfbuzz.so.0` dynamically via `dlopen`/`dlsym` and invokes native C shaping APIs through `__ak_ccall`:

- `gui_typography_available(): bool`
- `gui_font_load(ttf_path: str, pixel_size: int): int` — Calls `FT_Init_FreeType`, `FT_New_Face`, `FT_Set_Pixel_Sizes`, and `hb_ft_font_create_referenced`.
- `gui_shape_text(font_h: int, text: str): int` — Allocates `hb_buffer_create`, adds UTF-8 text via `hb_buffer_add_utf8`, runs `hb_buffer_guess_segment_properties` + `hb_shape`, and extracts glyph IDs, UTF-8 byte cluster indices, and 26.6 fixed-point `x_advance`/`y_advance` metrics (`hb_glyph_info_t` / `hb_glyph_position_t`).
- `gui_shaped_count(sh)`, `gui_shaped_glyph_id(sh, idx)`, `gui_shaped_cluster(sh, idx)`, `gui_shaped_x_advance(sh, idx)`, `gui_shaped_width_px(sh)`, `gui_shaped_free(sh)`, `gui_font_free(font_h)`.

**Verification:** `tests/ethiopic_typography_v22.ak` verifies UTF-8 TUI alignment with Ge'ez titles/text, Ethiopic NFC canonicalization, and live FreeType2 + HarfBuzz shaping of `"ሰላም ዓለም ፩፪፫።"` against `/usr/share/fonts/truetype/noto/NotoSansEthiopic-Regular.ttf` (12 shaped glyphs, 0 missing glyphs, exact UTF-8 byte clusters, positive pixel advance).
