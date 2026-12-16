#define _POSIX_C_SOURCE 200809L
#include "runtime.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define AK_ALLOC_MAGIC 0x414B5355u
#define AK_FREED_MAGIC 0x44454144u

typedef struct AksumAllocHeader {
    struct AksumAllocHeader *prev;
    struct AksumAllocHeader *next;
    size_t size;
    uint32_t magic;
    uint32_t pad;
} AksumAllocHeader;

static AksumAllocHeader *g_alloc_head = NULL;
static int64_t g_live_bytes = 0;
static int64_t g_peak_bytes = 0;
static int64_t g_alloc_count = 0;
static int64_t g_free_count = 0;
static volatile int g_alloc_lock = 0;

static void rt_alloc_lock(void) {
    while (__atomic_exchange_n(&g_alloc_lock, 1, __ATOMIC_ACQUIRE) != 0) {}
}

static void rt_alloc_unlock(void) {
    __atomic_store_n(&g_alloc_lock, 0, __ATOMIC_RELEASE);
}

static void aksum_rt_print_backtrace(void) {
    void *rbp = __builtin_frame_address(0);
    for (int depth = 0; depth < 16 && rbp != NULL; depth++) {
        uintptr_t addr = (uintptr_t)rbp;
        if ((addr & 7u) != 0 || addr < 0x1000u) break;
        void **frame = (void **)rbp;
        void *next_rbp = frame[0];
        void *ret_addr = frame[1];
        if (!ret_addr) break;
        fprintf(stderr, "  bt #%d: %p\n", depth, ret_addr);
        if (next_rbp <= rbp || ((uintptr_t)next_rbp - (uintptr_t)rbp) > 0x1000000u) break;
        rbp = next_rbp;
    }
}

void aksum_rt_init(void) {
    /* Ensure deterministic UTF-8 stdout flushing across pipes and terminals */
    setvbuf(stdout, NULL, _IOLBF, 0);
}

void aksum_rt_shutdown(void) {
    fflush(stdout);
    fflush(stderr);
    rt_alloc_lock();
    const char *dbg = getenv("AKSUM_MEM_DEBUG");
    if (dbg && strcmp(dbg, "1") == 0 && g_live_bytes > 0) {
        fprintf(stderr,
                "aksum mem debug: live_bytes=%" PRId64 " peak_bytes=%" PRId64
                " allocs=%" PRId64 " frees=%" PRId64 "\n",
                g_live_bytes, g_peak_bytes, g_alloc_count, g_free_count);
    }
    AksumAllocHeader *cur = g_alloc_head;
    while (cur) {
        AksumAllocHeader *next = cur->next;
        cur->magic = 0;
        free(cur);
        cur = next;
    }
    g_alloc_head = NULL;
    g_live_bytes = 0;
    rt_alloc_unlock();
}

void *aksum_alloc(size_t size) {
    size_t actual = size == 0 ? 1 : size;
    if (actual > SIZE_MAX - sizeof(AksumAllocHeader)) {
        fprintf(stderr, "aksum runtime error: allocation size overflow\n");
        aksum_rt_print_backtrace();
        aksum_rt_shutdown();
        exit(1);
    }
    AksumAllocHeader *hdr = (AksumAllocHeader *)calloc(1, sizeof(AksumAllocHeader) + actual);
    if (!hdr) {
        fprintf(stderr, "aksum runtime error: out of memory allocating %zu bytes\n", actual);
        aksum_rt_print_backtrace();
        aksum_rt_shutdown();
        exit(1);
    }
    hdr->size = actual;
    hdr->magic = AK_ALLOC_MAGIC;
    hdr->prev = NULL;
    rt_alloc_lock();
    hdr->next = g_alloc_head;
    if (g_alloc_head) {
        g_alloc_head->prev = hdr;
    }
    g_alloc_head = hdr;
    g_alloc_count++;
    g_live_bytes += (int64_t)actual;
    if (g_live_bytes > g_peak_bytes) {
        g_peak_bytes = g_live_bytes;
    }
    rt_alloc_unlock();
    return (void *)(hdr + 1);
}

void aksum_free(void *ptr) {
    if (!ptr) return;
    AksumAllocHeader *hdr = ((AksumAllocHeader *)ptr) - 1;
    rt_alloc_lock();
    if (hdr->magic == AK_FREED_MAGIC) {
        rt_alloc_unlock();
        fprintf(stderr, "aksum runtime error: double free detected at %p\n", ptr);
        aksum_rt_print_backtrace();
        aksum_rt_shutdown();
        exit(1);
    }
    if (hdr->magic != AK_ALLOC_MAGIC) {
        rt_alloc_unlock();
        return;
    }
    if (hdr->prev) hdr->prev->next = hdr->next;
    if (hdr->next) hdr->next->prev = hdr->prev;
    if (g_alloc_head == hdr) g_alloc_head = hdr->next;
    g_free_count++;
    g_live_bytes -= (int64_t)hdr->size;
    if (g_live_bytes < 0) g_live_bytes = 0;
    hdr->magic = AK_FREED_MAGIC;
    rt_alloc_unlock();
    free(hdr);
}

int64_t aksum_rt_mem_live_bytes(void) {
    rt_alloc_lock();
    int64_t v = g_live_bytes;
    rt_alloc_unlock();
    return v;
}
int64_t aksum_rt_mem_peak_bytes(void) {
    rt_alloc_lock();
    int64_t v = g_peak_bytes;
    rt_alloc_unlock();
    return v;
}
int64_t aksum_rt_mem_alloc_count(void) {
    rt_alloc_lock();
    int64_t v = g_alloc_count;
    rt_alloc_unlock();
    return v;
}
int64_t aksum_rt_mem_free_count(void) {
    rt_alloc_lock();
    int64_t v = g_free_count;
    rt_alloc_unlock();
    return v;
}

void *aksum_rt_alloc(int64_t size) {
    if (size <= 0) return aksum_alloc(1);
    return aksum_alloc((size_t)size);
}

void aksum_rt_free(void *ptr) {
    aksum_free(ptr);
}

void *aksum_rt_memcpy(void *dst, const void *src, int64_t n) {
    if (dst && src && n > 0) {
        memcpy(dst, src, (size_t)n);
    }
    return dst;
}

static void rt_panic(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    aksum_rt_print_backtrace();
    aksum_rt_shutdown();
    exit(1);
}

void aksum_rt_div_check(int64_t divisor, int64_t line, int64_t col) {
    if (divisor == 0) {
        fprintf(stderr, "[%" PRId64 ":%" PRId64 "] ስህተት: በዜሮ መካፈል አይቻልም (Division by zero)\n",
                line, col);
        aksum_rt_print_backtrace();
        aksum_rt_shutdown();
        exit(1);
    }
}

void aksum_rt_print_i64(int64_t v) {
    printf("%" PRId64, v);
}

void aksum_rt_print_u64(uint64_t v) {
    printf("%" PRIu64, v);
}

void aksum_rt_print_f64(double v) {
    printf("%.15g", v);
}

void aksum_rt_print_str(const char *s) {
    fputs(s ? s : "", stdout);
}

void aksum_rt_print_bool(int64_t b) {
    fputs(b ? "true" : "false", stdout);
}

void aksum_rt_print_char(const char *s) {
    fputs(s ? s : "", stdout);
}

void aksum_rt_print_array(const AksumArray *arr) {
    if (!arr) {
        fputs("[]", stdout);
        return;
    }
    putchar('[');
    for (int64_t i = 0; i < arr->len; i++) {
        if (i > 0) fputs(", ", stdout);
        switch ((AksumElemKind)arr->elem_kind) {
            case AK_ELEM_STR:
                aksum_rt_print_str((const char *)(intptr_t)arr->items[i]);
                break;
            case AK_ELEM_BOOL:
                aksum_rt_print_bool(arr->items[i]);
                break;
            case AK_ELEM_F64: {
                double d = 0.0;
                memcpy(&d, &arr->items[i], sizeof(double));
                aksum_rt_print_f64(d);
                break;
            }
            case AK_ELEM_ARRAY:
                aksum_rt_print_array((const AksumArray *)(intptr_t)arr->items[i]);
                break;
            default:
                aksum_rt_print_i64(arr->items[i]);
                break;
        }
    }
    putchar(']');
}

void aksum_rt_print_space(void) {
    putchar(' ');
}

void aksum_rt_print_nl(void) {
    putchar('\n');
}

const char *aksum_rt_i64_to_str(int64_t v) {
    char *buf = (char *)aksum_alloc(32);
    snprintf(buf, 32, "%" PRId64, v);
    return buf;
}

const char *aksum_rt_u64_to_str(uint64_t v) {
    char *buf = (char *)aksum_alloc(32);
    snprintf(buf, 32, "%" PRIu64, v);
    return buf;
}

const char *aksum_rt_f64_to_str(double v) {
    char *buf = (char *)aksum_alloc(48);
    snprintf(buf, 48, "%.15g", v);
    return buf;
}

const char *aksum_rt_bool_to_str(int64_t b) {
    char *buf = (char *)aksum_alloc(8);
    strcpy(buf, b ? "true" : "false");
    return buf;
}

const char *aksum_rt_str_concat(const char *a, const char *b) {
    const char *sa = a ? a : "";
    const char *sb = b ? b : "";
    size_t la = strlen(sa);
    size_t lb = strlen(sb);
    char *out = (char *)aksum_alloc(la + lb + 1);
    memcpy(out, sa, la);
    memcpy(out + la, sb, lb);
    out[la + lb] = '\0';
    return out;
}

int64_t aksum_rt_str_eq(const char *a, const char *b) {
    const char *sa = a ? a : "";
    const char *sb = b ? b : "";
    return strcmp(sa, sb) == 0 ? 1 : 0;
}

static size_t utf8_cp_len(unsigned char c) {
    if ((c & 0x80u) == 0) return 1;
    if ((c & 0xE0u) == 0xC0u) return 2;
    if ((c & 0xF0u) == 0xE0u) return 3;
    if ((c & 0xF8u) == 0xF0u) return 4;
    return 1;
}

int64_t aksum_rt_str_len(const char *s) {
    if (!s) return 0;
    const unsigned char *p = (const unsigned char *)s;
    int64_t count = 0;
    while (*p) {
        size_t adv = utf8_cp_len(*p);
        for (size_t i = 0; i < adv && *p; i++) p++;
        count++;
    }
    return count;
}

const char *aksum_rt_str_char_at(const char *s, int64_t idx) {
    if (!s) rt_panic("የጽሑፍ ወሰን ስህተት: null string");
    if (idx < 0) {
        fprintf(stderr, "የጽሑፍ ወሰን ስህተት: index %" PRId64 " out of bounds\n", idx);
        aksum_rt_shutdown();
        exit(1);
    }
    const unsigned char *p = (const unsigned char *)s;
    int64_t cur = 0;
    while (*p) {
        size_t adv = utf8_cp_len(*p);
        size_t actual = 0;
        while (actual < adv && p[actual]) actual++;
        if (cur == idx) {
            char *out = (char *)aksum_alloc(actual + 1);
            memcpy(out, p, actual);
            out[actual] = '\0';
            return out;
        }
        p += actual;
        cur++;
    }
    fprintf(stderr, "የጽሑፍ ወሰን ስህተት: index %" PRId64 " out of bounds\n", idx);
    aksum_rt_shutdown();
    exit(1);
}

AksumArray *aksum_rt_array_new(int64_t initial_cap, int64_t elem_kind) {
    int64_t cap = initial_cap > 4 ? initial_cap : 4;
    if ((uint64_t)cap > SIZE_MAX / sizeof(int64_t)) {
        rt_panic("የድርድር ስህተት: array capacity overflow");
    }
    AksumArray *arr = (AksumArray *)aksum_alloc(sizeof(AksumArray));
    arr->items = (int64_t *)aksum_alloc((size_t)cap * sizeof(int64_t));
    arr->len = 0;
    arr->cap = cap;
    arr->elem_kind = elem_kind;
    return arr;
}

void aksum_rt_array_push(AksumArray *arr, int64_t val) {
    if (!arr) rt_panic("የድርድር ስህተት: null array");
    if (arr->len >= arr->cap) {
        if (arr->cap > (int64_t)(SIZE_MAX / (2u * sizeof(int64_t)))) {
            rt_panic("የድርድር ስህተት: array growth overflow");
        }
        int64_t new_cap = arr->cap > 0 ? arr->cap * 2 : 4;
        int64_t *new_items = (int64_t *)aksum_alloc((size_t)new_cap * sizeof(int64_t));
        if (arr->items && arr->len > 0) {
            memcpy(new_items, arr->items, (size_t)arr->len * sizeof(int64_t));
        }
        aksum_free(arr->items);
        arr->items = new_items;
        arr->cap = new_cap;
    }
    arr->items[arr->len++] = val;
}

int64_t aksum_rt_array_get(const AksumArray *arr, int64_t idx, int64_t line, int64_t col) {
    if (!arr || idx < 0 || idx >= arr->len) {
        fprintf(stderr, "[%" PRId64 ":%" PRId64 "] የድርድር ወሰን ስህተት: index %" PRId64 " out of bounds (length %" PRId64 ")\n",
                line, col, idx, arr ? arr->len : 0);
        aksum_rt_shutdown();
        exit(1);
    }
    return arr->items[idx];
}

void aksum_rt_array_set(AksumArray *arr, int64_t idx, int64_t val, int64_t line, int64_t col) {
    if (!arr || idx < 0 || idx >= arr->len) {
        fprintf(stderr, "[%" PRId64 ":%" PRId64 "] የድርድር ወሰን ስህተት: index %" PRId64 " out of bounds (length %" PRId64 ")\n",
                line, col, idx, arr ? arr->len : 0);
        aksum_rt_shutdown();
        exit(1);
    }
    arr->items[idx] = val;
}

int64_t aksum_rt_array_len(const AksumArray *arr) {
    return arr ? arr->len : 0;
}

AksumStruct *aksum_rt_struct_new(int64_t field_count) {
    int64_t cnt = field_count > 0 ? field_count : 1;
    if ((uint64_t)cnt > SIZE_MAX / sizeof(int64_t)) {
        rt_panic("የመዋቅር ስህተት: struct field count overflow");
    }
    AksumStruct *st = (AksumStruct *)aksum_alloc(sizeof(AksumStruct));
    st->fields = (int64_t *)aksum_alloc((size_t)cnt * sizeof(int64_t));
    st->field_count = cnt;
    return st;
}

int64_t aksum_rt_struct_get(const AksumStruct *st, int64_t field_idx) {
    if (!st || field_idx < 0 || field_idx >= st->field_count) {
        rt_panic("የመዋቅር መስክ ወሰን ስህተት (Struct field out of bounds)");
    }
    return st->fields[field_idx];
}

void aksum_rt_struct_set(AksumStruct *st, int64_t field_idx, int64_t val) {
    if (!st || field_idx < 0 || field_idx >= st->field_count) {
        rt_panic("የመዋቅር መስክ ወሰን ስህተት (Struct field out of bounds)");
    }
    st->fields[field_idx] = val;
}

int64_t aksum_rt_abs(int64_t v) {
    if (v == INT64_MIN) return v;
    return v < 0 ? -v : v;
}

int64_t aksum_rt_min(int64_t a, int64_t b) {
    return a < b ? a : b;
}

int64_t aksum_rt_max(int64_t a, int64_t b) {
    return a > b ? a : b;
}

static void append_two_digit_geez(char *dst, size_t dst_sz, int v) {
    static const char *units[] = {"", "፩", "፪", "፫", "፬", "፭", "፮", "፯", "፰", "፱"};
    static const char *tens[]  = {"", "፲", "፳", "፴", "፵", "፶", "፷", "፸", "፹", "፺"};
    size_t cur = strlen(dst);
    snprintf(dst + cur, dst_sz - cur, "%s%s", tens[v / 10], units[v % 10]);
}

const char *aksum_rt_to_geez_num(int64_t n) {
    if (n <= 0 || n >= 10000) {
        return aksum_rt_i64_to_str(n);
    }
    char *buf = (char *)aksum_alloc(64);
    buf[0] = '\0';
    if (n < 100) {
        append_two_digit_geez(buf, 64, (int)n);
        return buf;
    }
    int h = (int)(n / 100);
    int rem = (int)(n % 100);
    if (h > 1) {
        append_two_digit_geez(buf, 64, h);
    }
    size_t cur = strlen(buf);
    snprintf(buf + cur, 64 - cur, "፻");
    if (rem > 0) {
        append_two_digit_geez(buf, 64, rem);
    }
    return buf;
}

const char *aksum_rt_read_line(void) {
    size_t cap = 128;
    size_t len = 0;
    char *tmp = (char *)malloc(cap);
    if (!tmp) return aksum_alloc(1);
    int ch;
    while ((ch = fgetc(stdin)) != EOF && ch != '\n') {
        if (len + 2 >= cap) {
            if (cap > SIZE_MAX / 2) {
                free(tmp);
                return aksum_alloc(1);
            }
            cap *= 2;
            char *next = (char *)realloc(tmp, cap);
            if (!next) {
                free(tmp);
                return aksum_alloc(1);
            }
            tmp = next;
        }
        tmp[len++] = (char)ch;
    }
    if (len > 0 && tmp[len - 1] == '\r') len--;
    char *out = (char *)aksum_alloc(len + 1);
    if (len > 0) memcpy(out, tmp, len);
    out[len] = '\0';
    free(tmp);
    return out;
}

const char *aksum_rt_file_read(const char *path) {
    if (!path) return (const char *)aksum_alloc(1);
    FILE *f = fopen(path, "rb");
    if (!f) return (const char *)aksum_alloc(1);
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        (uint64_t)st.st_size > (256ULL * 1024ULL * 1024ULL)) {
        fclose(f);
        return (const char *)aksum_alloc(1);
    }
    size_t sz = (size_t)st.st_size;
    char *out = (char *)aksum_alloc(sz + 1);
    size_t rd = sz > 0 ? fread(out, 1, sz, f) : 0;
    out[rd] = '\0';
    fclose(f);
    return out;
}

int64_t aksum_rt_file_write(const char *path, const char *content) {
    if (!path) return 0;
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    const char *data = content ? content : "";
    size_t len = strlen(data);
    size_t wr = fwrite(data, 1, len, f);
    fclose(f);
    return wr == len ? 1 : 0;
}
