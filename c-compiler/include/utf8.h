#ifndef AKSUM_UTF8_H
#define AKSUM_UTF8_H

#include "diag.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Decodes a single UTF-8 codepoint strictly (rejects overlong, surrogate, >0x10FFFF, truncated). */
size_t utf8_decode_strict(const char *bytes, size_t len, uint32_t *out_cp, bool *out_valid);

/* Encodes a Unicode scalar value to UTF-8 (returns 1..4, or 0 if invalid). */
size_t utf8_encode(uint32_t cp, char out[4]);

/* Validates raw UTF-8 buffer and emits diagnostics for invalid byte sequences or U+FFFD. */
bool utf8_validate_buffer(const char *bytes, size_t len, DiagList *diags);

/* Normalizes valid UTF-8 to canonical NFC (allocates new null-terminated buffer). */
char *utf8_normalize_nfc(const char *bytes, size_t len, size_t *out_len);

/* Codepoint classification for AKSUM Ge'ez + Unicode lexing */
bool utf8_is_combining_mark(uint32_t cp);
bool utf8_is_geez_letter(uint32_t cp);
bool utf8_is_ethiopic_numeral(uint32_t cp);
bool utf8_is_ident_start(uint32_t cp);
bool utf8_is_ident_continue(uint32_t cp);
bool utf8_is_digit(uint32_t cp);
bool utf8_is_hex_digit(uint32_t cp);

/* Parses an Ethiopic numeral sequence (U+1369..U+137C) into an int64 value (returns -1 on error). */
int64_t utf8_parse_ethiopic_numeral(const char *bytes, size_t len);
bool utf8_parse_ethiopic_numeral_checked(const char *bytes, size_t len, int64_t *out_val,
                                         bool *out_invalid_seq, bool *out_overflow);

#endif
