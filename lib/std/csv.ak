/// AKSUM Standard Library: csv
/// RFC 4180 CSV parser and formatter.

import "std/str";
import "std/collections";

func csv_parse(src: str): int {
    var doc = vec_new();
    var slen = __ak_str_byte_len(src);
    if (slen == 0) { return doc; }
    var ptr = __ak_str_ptr(src);

    var row = vec_new();
    var sb = sb_new();
    var in_quotes = false;
    var has_content = false;
    var i = 0;

    while (i < slen) {
        var b = __ak_mem_read8(ptr, i);
        has_content = true;
        if (in_quotes) {
            if (b == 34) {
                if (i + 1 < slen && __ak_mem_read8(ptr, i + 1) == 34) {
                    sb_append_byte(sb, 34);
                    i += 2;
                } else {
                    in_quotes = false;
                    i += 1;
                }
            } else {
                sb_append_byte(sb, b);
                i += 1;
            }
        } else {
            if (b == 34) {
                in_quotes = true;
                i += 1;
            } else if (b == 44) {
                svec_push(row, sb_finish(sb));
                sb = sb_new();
                i += 1;
            } else if (b == 13 || b == 10) {
                if (b == 13 && i + 1 < slen && __ak_mem_read8(ptr, i + 1) == 10) {
                    i += 1;
                }
                svec_push(row, sb_finish(sb));
                vec_push(doc, row);
                row = vec_new();
                sb = sb_new();
                has_content = false;
                i += 1;
            } else {
                sb_append_byte(sb, b);
                i += 1;
            }
        }
    }

    if (has_content || vec_len(row) > 0 || sb_len(sb) > 0) {
        svec_push(row, sb_finish(sb));
        vec_push(doc, row);
    } else {
        sb_free(sb);
        vec_free(row);
    }
    return doc;
}

func csv_rows(doc: int): int {
    return vec_len(doc);
}

func csv_cols(doc: int, r: int): int {
    var row = vec_get(doc, r);
    if (row == 0) { return 0; }
    return vec_len(row);
}

func csv_cell(doc: int, r: int, c: int): str {
    var row = vec_get(doc, r);
    if (row == 0) { return ""; }
    return svec_get(row, c);
}

func csv_needs_quote(cell: str): bool {
    var p = __ak_str_ptr(cell);
    var n = __ak_str_byte_len(cell);
    var i = 0;
    while (i < n) {
        var b = __ak_mem_read8(p, i);
        if (b == 44 || b == 34 || b == 10 || b == 13) {
            return true;
        }
        i += 1;
    }
    return false;
}

func csv_stringify(doc: int): str {
    var sb = sb_new();
    var nrows = vec_len(doc);
    var r = 0;
    while (r < nrows) {
        var row = vec_get(doc, r);
        var ncols = vec_len(row);
        var c = 0;
        while (c < ncols) {
            if (c > 0) { sb_append_byte(sb, 44); }
            var cell = svec_get(row, c);
            if (csv_needs_quote(cell)) {
                sb_append_byte(sb, 34);
                var cp = __ak_str_ptr(cell);
                var clen = __ak_str_byte_len(cell);
                var k = 0;
                while (k < clen) {
                    var b = __ak_mem_read8(cp, k);
                    if (b == 34) {
                        sb_append_byte(sb, 34);
                        sb_append_byte(sb, 34);
                    } else {
                        sb_append_byte(sb, b);
                    }
                    k += 1;
                }
                sb_append_byte(sb, 34);
            } else {
                sb_append(sb, cell);
            }
            c += 1;
        }
        sb_append_byte(sb, 10);
        r += 1;
    }
    return sb_finish(sb);
}

func csv_free(doc: int): void {
    if (doc == 0) { return; }
    var nrows = vec_len(doc);
    var r = 0;
    while (r < nrows) {
        vec_free(vec_get(doc, r));
        r += 1;
    }
    vec_free(doc);
}
