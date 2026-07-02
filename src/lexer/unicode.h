#ifndef AKSUM_UNICODE_H
#define AKSUM_UNICODE_H

#include "unicode.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h> // Added this

size_t utf8_decode(const char* str, size_t len, uint32_t* codepoint);
size_t utf8_encode(uint32_t codepoint, char* buffer);
bool utf8_is_letter(uint32_t codepoint);
bool utf8_is_digit(uint32_t codepoint);
bool utf8_is_whitespace(uint32_t codepoint);
bool utf8_is_geez(uint32_t codepoint);
bool utf8_is_identifier_start(uint32_t codepoint);
bool utf8_is_identifier_continue(uint32_t codepoint);

#endif
