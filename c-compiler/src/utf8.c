#include "utf8.h"
#include "mem.h"
#include <string.h>

size_t utf8_decode_strict(const char *bytes, size_t len, uint32_t *out_cp, bool *out_valid) {
    if (len == 0 || !bytes) {
        if (out_cp) *out_cp = 0;
        if (out_valid) *out_valid = false;
        return 0;
    }

    unsigned char b0 = (unsigned char)bytes[0];
    if (b0 < 0x80) {
        if (out_cp) *out_cp = b0;
        if (out_valid) *out_valid = true;
        return 1;
    }

    if ((b0 & 0xE0) == 0xC0) {
        if (len < 2) goto invalid;
        unsigned char b1 = (unsigned char)bytes[1];
        if ((b1 & 0xC0) != 0x80) goto invalid;
        uint32_t cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)(b1 & 0x3F);
        if (cp < 0x80) goto invalid; /* overlong */
        if (out_cp) *out_cp = cp;
        if (out_valid) *out_valid = true;
        return 2;
    }

    if ((b0 & 0xF0) == 0xE0) {
        if (len < 3) goto invalid;
        unsigned char b1 = (unsigned char)bytes[1];
        unsigned char b2 = (unsigned char)bytes[2];
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) goto invalid;
        uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) |
                      ((uint32_t)(b1 & 0x3F) << 6) |
                      (uint32_t)(b2 & 0x3F);
        if (cp < 0x800) goto invalid; /* overlong */
        if (cp >= 0xD800 && cp <= 0xDFFF) goto invalid; /* surrogate */
        if (out_cp) *out_cp = cp;
        if (out_valid) *out_valid = true;
        return 3;
    }

    if ((b0 & 0xF8) == 0xF0) {
        if (len < 4) goto invalid;
        unsigned char b1 = (unsigned char)bytes[1];
        unsigned char b2 = (unsigned char)bytes[2];
        unsigned char b3 = (unsigned char)bytes[3];
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80) goto invalid;
        uint32_t cp = ((uint32_t)(b0 & 0x07) << 18) |
                      ((uint32_t)(b1 & 0x3F) << 12) |
                      ((uint32_t)(b2 & 0x3F) << 6) |
                      (uint32_t)(b3 & 0x3F);
        if (cp < 0x10000 || cp > 0x10FFFF) goto invalid;
        if (out_cp) *out_cp = cp;
        if (out_valid) *out_valid = true;
        return 4;
    }

invalid:
    if (out_cp) *out_cp = 0xFFFD;
    if (out_valid) *out_valid = false;
    return 1;
}

size_t utf8_encode(uint32_t cp, char out[4]) {
    if (cp <= 0x7F) {
        out[0] = (char)cp;
        return 1;
    } else if (cp <= 0x7FF) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    } else if (cp <= 0xFFFF) {
        if (cp >= 0xD800 && cp <= 0xDFFF) return 0;
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    } else if (cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    return 0;
}

bool utf8_validate_buffer(const char *bytes, size_t len, DiagList *diags) {
    bool all_ok = true;
    size_t i = 0;
    size_t line = 1;
    size_t col = 1;

    while (i < len) {
        uint32_t cp = 0;
        bool valid = false;
        size_t adv = utf8_decode_strict(bytes + i, len - i, &cp, &valid);
        if (!valid || cp == 0xFFFD) {
            diag_add(diags, DIAG_ERROR, STAGE_UTF8, line, col,
                     "የተበላሸ UTF-8 ቅደም ተከተል (Invalid UTF-8 byte sequence at offset %zu)", i);
            all_ok = false;
        }
        i += adv;
        if (cp == '\n') {
            line++;
            col = 1;
        } else if (!utf8_is_combining_mark(cp)) {
            col++;
        }
    }
    return all_ok;
}

/* Canonical NFC composition table for common Latin/BMP decomposed pairs (zero external dependencies). */
typedef struct {
    uint32_t base;
    uint32_t mark;
    uint32_t composed;
} NfcPair;

static const NfcPair NFC_PAIRS[] = {
    {'A', 0x0300, 0x00C0}, {'A', 0x0301, 0x00C1}, {'A', 0x0302, 0x00C2},
    {'A', 0x0303, 0x00C3}, {'A', 0x0308, 0x00C4}, {'A', 0x030A, 0x00C5},
    {'C', 0x0327, 0x00C7}, {'E', 0x0300, 0x00C8}, {'E', 0x0301, 0x00C9},
    {'E', 0x0302, 0x00CA}, {'E', 0x0308, 0x00CB}, {'I', 0x0300, 0x00CC},
    {'I', 0x0301, 0x00CD}, {'I', 0x0302, 0x00CE}, {'I', 0x0308, 0x00CF},
    {'N', 0x0303, 0x00D1}, {'O', 0x0300, 0x00D2}, {'O', 0x0301, 0x00D3},
    {'O', 0x0302, 0x00D4}, {'O', 0x0303, 0x00D5}, {'O', 0x0308, 0x00D6},
    {'U', 0x0300, 0x00D9}, {'U', 0x0301, 0x00DA}, {'U', 0x0302, 0x00DB},
    {'U', 0x0308, 0x00DC}, {'Y', 0x0301, 0x00DD},
    {'a', 0x0300, 0x00E0}, {'a', 0x0301, 0x00E1}, {'a', 0x0302, 0x00E2},
    {'a', 0x0303, 0x00E3}, {'a', 0x0308, 0x00E4}, {'a', 0x030A, 0x00E5},
    {'c', 0x0327, 0x00E7}, {'e', 0x0300, 0x00E8}, {'e', 0x0301, 0x00E9},
    {'e', 0x0302, 0x00EA}, {'e', 0x0308, 0x00EB}, {'i', 0x0300, 0x00EC},
    {'i', 0x0301, 0x00ED}, {'i', 0x0302, 0x00EE}, {'i', 0x0308, 0x00EF},
    {'n', 0x0303, 0x00F1}, {'o', 0x0300, 0x00F2}, {'o', 0x0301, 0x00F3},
    {'o', 0x0302, 0x00F4}, {'o', 0x0303, 0x00F5}, {'o', 0x0308, 0x00F6},
    {'u', 0x0300, 0x00F9}, {'u', 0x0301, 0x00FA}, {'u', 0x0302, 0x00FB},
    {'u', 0x0308, 0x00FC}, {'y', 0x0301, 0x00FD}, {'y', 0x0308, 0x00FF}
};

static uint32_t lookup_nfc_compose(uint32_t base, uint32_t mark) {
    size_t count = sizeof(NFC_PAIRS) / sizeof(NFC_PAIRS[0]);
    for (size_t i = 0; i < count; i++) {
        if (NFC_PAIRS[i].base == base && NFC_PAIRS[i].mark == mark) {
            return NFC_PAIRS[i].composed;
        }
    }
    return 0;
}

char *utf8_normalize_nfc(const char *bytes, size_t len, size_t *out_len) {
    /* Strip UTF-8 BOM if present */
    size_t start = 0;
    if (len >= 3 && (unsigned char)bytes[0] == 0xEF &&
        (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF) {
        start = 3;
    }

    uint32_t *cps = (uint32_t *)ak_malloc((len + 1) * sizeof(uint32_t));
    size_t cp_count = 0;
    size_t i = start;

    while (i < len) {
        uint32_t cp = 0;
        bool valid = false;
        size_t adv = utf8_decode_strict(bytes + i, len - i, &cp, &valid);
        i += adv;

        if (cp_count > 0 && utf8_is_combining_mark(cp)) {
            uint32_t composed = lookup_nfc_compose(cps[cp_count - 1], cp);
            if (composed != 0) {
                cps[cp_count - 1] = composed;
                continue;
            }
        }
        cps[cp_count++] = cp;
    }

    char *out = (char *)ak_malloc(cp_count * 4 + 1);
    size_t pos = 0;
    for (size_t k = 0; k < cp_count; k++) {
        char tmp[4];
        size_t w = utf8_encode(cps[k], tmp);
        if (w == 0) {
            w = utf8_encode(0xFFFD, tmp);
        }
        memcpy(out + pos, tmp, w);
        pos += w;
    }
    out[pos] = '\0';
    free(cps);

    if (out_len) *out_len = pos;
    return out;
}

bool utf8_is_combining_mark(uint32_t cp) {
    if (cp >= 0x135D && cp <= 0x135F) return true; /* Ethiopic combining marks */
    if (cp >= 0x0300 && cp <= 0x036F) return true; /* Combining diacritical marks */
    if (cp >= 0x1AB0 && cp <= 0x1AFF) return true;
    if (cp >= 0x1DC0 && cp <= 0x1DFF) return true;
    if (cp >= 0xFE20 && cp <= 0xFE2F) return true;
    return false;
}

bool utf8_is_geez_letter(uint32_t cp) {
    return (cp >= 0x1200 && cp <= 0x135C) ||
           (cp >= 0x1380 && cp <= 0x138F) ||
           (cp >= 0x2D80 && cp <= 0x2DDF) ||
           (cp >= 0xAB00 && cp <= 0xAB2F);
}

bool utf8_is_ethiopic_numeral(uint32_t cp) {
    return cp >= 0x1369 && cp <= 0x137C;
}

bool utf8_is_ident_start(uint32_t cp) {
    if (utf8_is_geez_letter(cp)) return true;
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || cp == '_') return true;
    /* General Latin-1 / Extended alphabetic letters (excluding symbols/math) */
    if (cp >= 0x00C0 && cp <= 0x02AF && cp != 0x00D7 && cp != 0x00F7) return true;
    return false;
}

bool utf8_is_digit(uint32_t cp) {
    return cp >= '0' && cp <= '9';
}

bool utf8_is_hex_digit(uint32_t cp) {
    return utf8_is_digit(cp) || (cp >= 'a' && cp <= 'f') || (cp >= 'A' && cp <= 'F') || cp == '_';
}

bool utf8_is_ident_continue(uint32_t cp) {
    return utf8_is_ident_start(cp) || utf8_is_digit(cp) || utf8_is_combining_mark(cp);
}

bool utf8_parse_ethiopic_numeral_checked(const char *bytes, size_t len, int64_t *out_val,
                                         bool *out_invalid_seq, bool *out_overflow) {
    if (out_val) *out_val = 0;
    if (out_invalid_seq) *out_invalid_seq = false;
    if (out_overflow) *out_overflow = false;
    if (!bytes || len == 0) {
        if (out_invalid_seq) *out_invalid_seq = true;
        return false;
    }

    uint64_t total = 0;
    uint64_t current = 0;
    bool seen_ten = false;
    bool seen_unit = false;
    bool seen_hundred = false;
    size_t i = 0;

    while (i < len) {
        uint32_t cp = 0;
        bool valid = false;
        size_t adv = utf8_decode_strict(bytes + i, len - i, &cp, &valid);
        i += adv;
        if (!valid || !utf8_is_ethiopic_numeral(cp)) {
            if (out_invalid_seq) *out_invalid_seq = true;
            return false;
        }

        if (cp >= 0x1369 && cp <= 0x1371) {
            if (seen_unit) {
                if (out_invalid_seq) *out_invalid_seq = true;
                return false;
            }
            seen_unit = true;
            current += (uint64_t)(cp - 0x1369U + 1U);
        } else if (cp >= 0x1372 && cp <= 0x137A) {
            if (seen_ten || seen_unit) {
                if (out_invalid_seq) *out_invalid_seq = true;
                return false;
            }
            seen_ten = true;
            current += (uint64_t)(cp - 0x1372U + 1U) * 10ULL;
        } else if (cp == 0x137B) {
            if (seen_hundred) {
                if (out_invalid_seq) *out_invalid_seq = true;
                return false;
            }
            seen_hundred = true;
            seen_ten = false;
            seen_unit = false;
            uint64_t mult = (current == 0 ? 1ULL : current);
            if (mult > (uint64_t)INT64_MAX / 100ULL) {
                if (out_overflow) *out_overflow = true;
                return false;
            }
            current = mult * 100ULL;
        } else if (cp == 0x137C) {
            uint64_t base = (total == 0 && current == 0) ? 1ULL : (total + current);
            if (total > (uint64_t)INT64_MAX - current || base > (uint64_t)INT64_MAX / 10000ULL) {
                if (out_overflow) *out_overflow = true;
                return false;
            }
            total = base * 10000ULL;
            current = 0;
            seen_hundred = false;
            seen_ten = false;
            seen_unit = false;
        }
    }

    if (total > (uint64_t)INT64_MAX - current) {
        if (out_overflow) *out_overflow = true;
        return false;
    }
    if (out_val) *out_val = (int64_t)(total + current);
    return true;
}

int64_t utf8_parse_ethiopic_numeral(const char *bytes, size_t len) {
    int64_t val = 0;
    if (!utf8_parse_ethiopic_numeral_checked(bytes, len, &val, NULL, NULL)) {
        return -1;
    }
    return val;
}
