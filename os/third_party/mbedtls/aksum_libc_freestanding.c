/* Freestanding minimal C runtime helpers for Mbed TLS v3.6.2 inside AKSUM OS kernel.
 * Zero host libc or POSIX dependencies.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0) return dst;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    while (n--) *d++ = v;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (n--) {
        if (*pa != *pb) return (int)*pa - (int)*pb;
        pa++;
        pb++;
    }
    return 0;
}

void *memchr(const void *s, int c, size_t n) {
    const uint8_t *p = (const uint8_t *)s;
    uint8_t v = (uint8_t)c;
    while (n--) {
        if (*p == v) return (void *)p;
        p++;
    }
    return NULL;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s && s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && (*a == *b)) { a++; b++; n--; }
    if (n == 0) return 0;
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

char *strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = '\0';
    return dst;
}

char *strchr(const char *s, int c) {
    char ch = (char)c;
    while (*s) {
        if (*s == ch) return (char *)s;
        s++;
    }
    return (ch == '\0') ? (char *)s : NULL;
}

char *strstr(const char *hay, const char *needle) {
    if (!*needle) return (char *)hay;
    for (; *hay; hay++) {
        const char *h = hay;
        const char *n = needle;
        while (*h && *n && *h == *n) { h++; n++; }
        if (!*n) return (char *)hay;
    }
    return NULL;
}

/* Constant-time wipe for sensitive key material (MBEDTLS_PLATFORM_ZEROIZE_ALT) */
void mbedtls_platform_zeroize(void *buf, size_t len) {
    volatile uint8_t *p = (volatile uint8_t *)buf;
    while (len--) *p++ = 0;
}

static void out_ch(char *buf, size_t cap, size_t *pos, char c) {
    if (buf && cap > 0 && (*pos + 1) < cap) {
        buf[*pos] = c;
    }
    (*pos)++;
}

static void out_str(char *buf, size_t cap, size_t *pos, const char *s, size_t max_len) {
    if (!s) s = "(null)";
    size_t i = 0;
    while (s[i] && i < max_len) {
        out_ch(buf, cap, pos, s[i++]);
    }
}

static void out_uint(char *buf, size_t cap, size_t *pos, uint64_t v, unsigned base, int upper, int width, char pad) {
    char tmp[32];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v > 0 && n < 30) {
            tmp[n++] = digits[v % base];
            v /= base;
        }
    }
    while (n < width) {
        out_ch(buf, cap, pos, pad);
        width--;
    }
    while (n > 0) {
        out_ch(buf, cap, pos, tmp[--n]);
    }
}

int aksum_vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap) {
    size_t pos = 0;
    if (!fmt) {
        if (buf && cap > 0) buf[0] = '\0';
        return 0;
    }
    while (*fmt) {
        if (*fmt != '%') {
            out_ch(buf, cap, &pos, *fmt++);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        int is_long = 0;
        if (*fmt == '0') { pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        if (*fmt == '.') {
            fmt++;
            while (*fmt >= '0' && *fmt <= '9') fmt++;
        }
        while (*fmt == 'l' || *fmt == 'z' || *fmt == 'h') {
            if (*fmt == 'l' || *fmt == 'z') is_long++;
            fmt++;
        }
        switch (*fmt) {
            case 's': {
                const char *s = va_arg(ap, const char *);
                out_str(buf, cap, &pos, s, 4096);
                break;
            }
            case 'c': {
                char c = (char)va_arg(ap, int);
                out_ch(buf, cap, &pos, c);
                break;
            }
            case 'd':
            case 'i': {
                int64_t val = is_long ? va_arg(ap, int64_t) : (int64_t)va_arg(ap, int);
                if (val < 0) {
                    out_ch(buf, cap, &pos, '-');
                    out_uint(buf, cap, &pos, (uint64_t)(-val), 10, 0, width > 0 ? width - 1 : 0, pad);
                } else {
                    out_uint(buf, cap, &pos, (uint64_t)val, 10, 0, width, pad);
                }
                break;
            }
            case 'u': {
                uint64_t val = is_long ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned int);
                out_uint(buf, cap, &pos, val, 10, 0, width, pad);
                break;
            }
            case 'x':
            case 'X': {
                uint64_t val = is_long ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned int);
                out_uint(buf, cap, &pos, val, 16, (*fmt == 'X'), width, pad);
                break;
            }
            case 'p': {
                uintptr_t p = (uintptr_t)va_arg(ap, void *);
                out_str(buf, cap, &pos, "0x", 2);
                out_uint(buf, cap, &pos, (uint64_t)p, 16, 0, 0, '0');
                break;
            }
            case '%':
                out_ch(buf, cap, &pos, '%');
                break;
            default:
                out_ch(buf, cap, &pos, *fmt ? *fmt : '%');
                break;
        }
        if (*fmt) fmt++;
    }
    if (buf && cap > 0) {
        buf[(pos < cap) ? pos : (cap - 1)] = '\0';
    }
    return (int)pos;
}

int aksum_snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = aksum_vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return r;
}

void abort(void) {
    __asm__ volatile("cli; 1: hlt; jmp 1b");
    __builtin_unreachable();
}

void aksum_tls_exit_alt(int status) {
    (void)status;
    abort();
}

/* ---------- Freestanding Calendar Time, IPv4 inet_pton & __memset_chk ---------- */
extern uint64_t aksum_tls_get_unix_time(void);

struct aksum_tm {
    int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year;
    int tm_wday, tm_yday, tm_isdst;
    long tm_gmtoff;
    const char *tm_zone;
};

struct aksum_timespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

static int is_leap(int64_t y) {
    return ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
}

int64_t time(int64_t *tloc) {
    int64_t now = (int64_t)aksum_tls_get_unix_time();
    if (tloc) *tloc = now;
    return now;
}

int clock_gettime(int clk_id, struct aksum_timespec *tp) {
    (void)clk_id;
    if (!tp) return -1;
    tp->tv_sec = (int64_t)aksum_tls_get_unix_time();
    tp->tv_nsec = 0;
    return 0;
}

/* Civil date from Unix epoch (Howard Hinnant's exact algorithm, freestanding & branch-minimal) */
struct aksum_tm *gmtime_r(const int64_t *timep, struct aksum_tm *result) {
    if (!timep || !result) return NULL;
    int64_t t = *timep;
    int64_t days = t / 86400;
    int64_t rem = t % 86400;
    if (rem < 0) { rem += 86400; days -= 1; }

    result->tm_hour = (int)(rem / 3600);
    rem %= 3600;
    result->tm_min = (int)(rem / 60);
    result->tm_sec = (int)(rem % 60);
    result->tm_wday = (int)((days + 4) % 7);
    if (result->tm_wday < 0) result->tm_wday += 7;

    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint64_t doe = (uint64_t)(z - era * 146097);
    uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint64_t mp = (5 * doy + 2) / 153;
    uint64_t d = doy - (153 * mp + 2) / 5 + 1;
    uint64_t m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y += 1;

    static const int mdays_cum[12] = {0,31,59,90,120,151,181,212,243,273,304,334};
    result->tm_year = (int)(y - 1900);
    result->tm_mon = (int)(m - 1);
    result->tm_mday = (int)d;
    result->tm_yday = mdays_cum[result->tm_mon] + result->tm_mday - 1 + ((result->tm_mon > 1 && is_leap(y)) ? 1 : 0);
    result->tm_isdst = 0;
    result->tm_gmtoff = 0;
    result->tm_zone = "UTC";
    return result;
}

int inet_pton(int af, const char *src, void *dst) {
    if (!src || !dst) return 0;
    if (af == 2) { /* AF_INET */
        uint8_t out[4];
        int oct = 0;
        const char *p = src;
        while (oct < 4) {
            if (*p < '0' || *p > '9') return 0;
            unsigned v = 0;
            int digits = 0;
            while (*p >= '0' && *p <= '9') {
                v = v * 10 + (unsigned)(*p - '0');
                p++;
                digits++;
                if (digits > 3 || v > 255) return 0;
            }
            out[oct++] = (uint8_t)v;
            if (oct < 4) {
                if (*p != '.') return 0;
                p++;
            } else if (*p != '\0') {
                return 0;
            }
        }
        memcpy(dst, out, 4);
        return 1;
    }
    return 0; /* IPv6 literals not used */
}

void *__memset_chk(void *dst, int c, size_t len, size_t dstlen) {
    if (len > dstlen) abort();
    return memset(dst, c, len);
}

void *__memcpy_chk(void *dst, const void *src, size_t len, size_t dstlen) {
    if (len > dstlen) abort();
    return memcpy(dst, src, len);
}

void *__memmove_chk(void *dst, const void *src, size_t len, size_t dstlen) {
    if (len > dstlen) abort();
    return memmove(dst, src, len);
}
