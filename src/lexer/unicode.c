#include "unicode.h"
#include <stdbool.h>
#include <stdint.h>


size_t utf8_decode(const char* str, size_t len, uint32_t* codepoint) {
    if (!str || len == 0) {
        *codepoint = 0;
        return 0;
    }
    
    unsigned char c = (unsigned char)str[0];
    
    if (c < 0x80) {
        *codepoint = c;
        return 1;
    }
    
    if ((c & 0xE0) == 0xC0 && len >= 2) {
        *codepoint = ((c & 0x1F) << 6) | (str[1] & 0x3F);
        return 2;
    }
    
    if ((c & 0xF0) == 0xE0 && len >= 3) {
        *codepoint = ((c & 0x0F) << 12) | ((str[1] & 0x3F) << 6) | (str[2] & 0x3F);
        return 3;
    }
    
    if ((c & 0xF8) == 0xF0 && len >= 4) {
        *codepoint = ((c & 0x07) << 18) | ((str[1] & 0x3F) << 12) | 
                     ((str[2] & 0x3F) << 6) | (str[3] & 0x3F);
        return 4;
    }
    
    *codepoint = 0xFFFD;
    return 1;
}

size_t utf8_encode(uint32_t codepoint, char* buffer) {
    if (!buffer) return 0;
    
    if (codepoint <= 0x7F) {
        buffer[0] = (char)codepoint;
        return 1;
    }
    
    if (codepoint <= 0x7FF) {
        buffer[0] = (char)(0xC0 | (codepoint >> 6));
        buffer[1] = (char)(0x80 | (codepoint & 0x3F));
        return 2;
    }
    
    if (codepoint <= 0xFFFF) {
        buffer[0] = (char)(0xE0 | (codepoint >> 12));
        buffer[1] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
        buffer[2] = (char)(0x80 | (codepoint & 0x3F));
        return 3;
    }
    
    if (codepoint <= 0x10FFFF) {
        buffer[0] = (char)(0xF0 | (codepoint >> 18));
        buffer[1] = (char)(0x80 | ((codepoint >> 12) & 0x3F));
        buffer[2] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
        buffer[3] = (char)(0x80 | (codepoint & 0x3F));
        return 4;
    }
    
    return 0;
}

bool utf8_is_letter(uint32_t codepoint) {
    if ((codepoint >= 'A' && codepoint <= 'Z') ||
        (codepoint >= 'a' && codepoint <= 'z')) {
        return true;
    }
    if (codepoint >= 0x1200 && codepoint <= 0x137F) return true;
    if (codepoint >= 0x1380 && codepoint <= 0x139F) return true;
    if (codepoint >= 0x2D80 && codepoint <= 0x2DDF) return true;
    if (codepoint == '_') return true;
    return false;
}

bool utf8_is_digit(uint32_t codepoint) {
    return codepoint >= '0' && codepoint <= '9';
}

bool utf8_is_whitespace(uint32_t codepoint) {
    return codepoint == ' ' || codepoint == '\t' || 
           codepoint == '\n' || codepoint == '\r' ||
           codepoint == '\f' || codepoint == '\v';
}

bool utf8_is_geez(uint32_t codepoint) {
    return (codepoint >= 0x1200 && codepoint <= 0x137F) ||
           (codepoint >= 0x1380 && codepoint <= 0x139F) ||
           (codepoint >= 0x2D80 && codepoint <= 0x2DDF);
}

bool utf8_is_identifier_start(uint32_t codepoint) {
    return utf8_is_letter(codepoint);
}

bool utf8_is_identifier_continue(uint32_t codepoint) {
    return utf8_is_letter(codepoint) || utf8_is_digit(codepoint);
}
