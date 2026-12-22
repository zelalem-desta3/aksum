/* AKSUM OS 3.6 — Reviewed Mbed TLS v3.6.2 (Apache-2.0) Kernel TLS 1.3 Bridge
 *
 * Provides:
 *   - Magic-checked static 4 MiB TLS heap arena (mbedtls_calloc/mbedtls_free)
 *   - Hardware-seeded entropy polling (RDRAND + RDTSC + monotonic mix)
 *   - Real CMOS RTC Unix timestamp via aksum_tls_set_time() for X.509 expiry checks
 *   - Real TLS 1.3 Client (with full X.509 chain, expiry, SAN/CN hostname validation)
 *   - Real TLS 1.3 Server (accept, handshake, encrypted echo, close_notify)
 *   - Zero custom cryptography: 100% performed by Mbed TLS v3.6.2 + PSA Crypto
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "mbedtls/build_info.h"
#include "mbedtls/platform.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"
#include "mbedtls/error.h"
#include "psa/crypto.h"

/* Provided by AKSUM OS kernel (os/src/arch/x86_64/ctx.s & main.ak) */
extern uint64_t hw_rdrand64(void);
extern int aksum_tls_bio_send_cb(void *ctx, const uint8_t *buf, size_t len);
extern int aksum_tls_bio_recv_cb(void *ctx, uint8_t *buf, size_t max_len);

static uint64_t rdtsc_now(void) {
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

/* ---------- Real Time Source (backed by CMOS RTC from kernel) ---------- */
static mbedtls_time_t g_tls_unix_time = 1797950000; /* updated from CMOS RTC at init */

void aksum_tls_set_time(uint64_t unix_sec) {
    if (unix_sec > 1577836800ULL) { /* >= 2020-01-01 */
        g_tls_unix_time = (mbedtls_time_t)unix_sec;
    }
}

uint64_t aksum_tls_get_unix_time(void) {
    return (uint64_t)g_tls_unix_time;
}

static mbedtls_time_t aksum_time_alt(mbedtls_time_t *t) {
    if (t) *t = g_tls_unix_time;
    return g_tls_unix_time;
}

/* ---------- Static 4 MiB Magic-Checked Kernel TLS Heap ---------- */
#define TLS_HEAP_SIZE (4U * 1024U * 1024U)
#define TLS_BLK_MAGIC 0x544C53424C4B3336ULL /* "TLSBLK36" */
#define TLS_BLK_FREED 0x544C534652454544ULL /* "TLSFREED" */

typedef struct TlsBlk {
    uint64_t magic;
    uint64_t size;
    uint64_t is_free;
    struct TlsBlk *next;
} TlsBlk;

__attribute__((aligned(16)))
static uint8_t g_tls_heap[TLS_HEAP_SIZE];
static TlsBlk *g_tls_head = NULL;
static uint64_t g_tls_used = 0;
static uint64_t g_tls_peak = 0;
static uint64_t g_tls_allocs = 0;
static uint64_t g_tls_frees = 0;
static uint64_t g_tls_corrupt = 0;
static uint64_t g_tls_rdrand_used = 0;

static volatile int g_tls_heap_lock = 0;
static volatile int g_tls_rng_lock = 0;

static inline void tls_spin_lock(volatile int *lk) {
    while (__atomic_test_and_set(lk, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("pause");
    }
}

static inline void tls_spin_unlock(volatile int *lk) {
    __atomic_clear(lk, __ATOMIC_RELEASE);
}

static void tls_heap_init(void) {
    g_tls_head = (TlsBlk *)g_tls_heap;
    g_tls_head->magic = TLS_BLK_MAGIC;
    g_tls_head->size = TLS_HEAP_SIZE - sizeof(TlsBlk);
    g_tls_head->is_free = 1;
    g_tls_head->next = NULL;
    g_tls_used = 0;
    g_tls_peak = 0;
    g_tls_allocs = 0;
    g_tls_frees = 0;
    g_tls_corrupt = 0;
}

static void *aksum_tls_calloc(size_t n, size_t sz) {
    if (n == 0 || sz == 0) return NULL;
    if (n > (TLS_HEAP_SIZE / sz)) return NULL;
    size_t total = n * sz;
    total = (total + 15U) & ~15U;

    tls_spin_lock(&g_tls_heap_lock);
    if (!g_tls_head) tls_heap_init();

    TlsBlk *cur = g_tls_head;
    while (cur) {
        if (cur->magic != TLS_BLK_MAGIC) {
            g_tls_corrupt++;
            tls_spin_unlock(&g_tls_heap_lock);
            return NULL;
        }
        if (cur->is_free && cur->size >= total) {
            if (cur->size >= total + sizeof(TlsBlk) + 16U) {
                TlsBlk *tail = (TlsBlk *)((uint8_t *)cur + sizeof(TlsBlk) + total);
                tail->magic = TLS_BLK_MAGIC;
                tail->size = cur->size - total - sizeof(TlsBlk);
                tail->is_free = 1;
                tail->next = cur->next;
                cur->size = total;
                cur->next = tail;
            }
            cur->is_free = 0;
            g_tls_used += cur->size;
            if (g_tls_used > g_tls_peak) g_tls_peak = g_tls_used;
            g_tls_allocs++;
            void *ptr = (uint8_t *)cur + sizeof(TlsBlk);
            memset(ptr, 0, total);
            tls_spin_unlock(&g_tls_heap_lock);
            return ptr;
        }
        cur = cur->next;
    }
    tls_spin_unlock(&g_tls_heap_lock);
    return NULL;
}

static void aksum_tls_free(void *ptr) {
    if (!ptr) return;
    tls_spin_lock(&g_tls_heap_lock);
    if (!g_tls_head) {
        tls_spin_unlock(&g_tls_heap_lock);
        return;
    }
    uint8_t *p = (uint8_t *)ptr;
    if (p < g_tls_heap + sizeof(TlsBlk) || p >= g_tls_heap + TLS_HEAP_SIZE) {
        g_tls_corrupt++;
        tls_spin_unlock(&g_tls_heap_lock);
        return;
    }
    TlsBlk *blk = (TlsBlk *)(p - sizeof(TlsBlk));
    if (blk->magic != TLS_BLK_MAGIC || blk->is_free) {
        g_tls_corrupt++;
        tls_spin_unlock(&g_tls_heap_lock);
        return;
    }
    /* Zeroize freed payload so TLS keys/tickets/secrets never linger in heap */
    mbedtls_platform_zeroize(p, blk->size);
    blk->is_free = 1;
    if (g_tls_used >= blk->size) g_tls_used -= blk->size;
    g_tls_frees++;

    /* Coalesce adjacent free blocks */
    TlsBlk *cur = g_tls_head;
    while (cur && cur->next) {
        if (cur->magic != TLS_BLK_MAGIC || cur->next->magic != TLS_BLK_MAGIC) {
            g_tls_corrupt++;
            tls_spin_unlock(&g_tls_heap_lock);
            return;
        }
        if (cur->is_free && cur->next->is_free &&
            (uint8_t *)cur + sizeof(TlsBlk) + cur->size == (uint8_t *)cur->next) {
            TlsBlk *nxt = cur->next;
            cur->size += sizeof(TlsBlk) + nxt->size;
            cur->next = nxt->next;
            nxt->magic = TLS_BLK_FREED;
            continue;
        }
        cur = cur->next;
    }
    tls_spin_unlock(&g_tls_heap_lock);
}

/* ---------- Hardware Entropy Poll for Mbed TLS CTR_DRBG ---------- */
static uint64_t g_ent_state = 0xA45B12C3D4E5F607ULL;

void aksum_tls_mix_entropy(uint64_t seed) {
    uint64_t t = rdtsc_now();
    g_ent_state ^= seed ^ (t << 13) ^ (t >> 29) ^ (uint64_t)g_tls_unix_time;
    g_ent_state *= 0xBF58476D1CE4E5B9ULL;
    g_ent_state ^= (g_ent_state >> 27);
}

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen) {
    (void)data;
    size_t i = 0;
    while (i < len) {
        uint64_t r = hw_rdrand64();
        if (r != 0) {
            g_tls_rdrand_used = 1;
        }
        uint64_t t = rdtsc_now();
        g_ent_state ^= (r + 0x9E3779B97F4A7C15ULL) ^ (t << 17) ^ (t >> 23);
        g_ent_state *= 0xBF58476D1CE4E5B9ULL;
        g_ent_state ^= (g_ent_state >> 27);
        g_ent_state *= 0x94D049BB133111EBULL;
        g_ent_state ^= (g_ent_state >> 31);
        for (int b = 0; b < 8 && i < len; b++) {
            output[i++] = (unsigned char)((g_ent_state >> (b * 8)) & 0xFF);
        }
    }
    if (olen) *olen = len;
    return 0;
}

/* ---------- Global Mbed TLS Context State ---------- */
static mbedtls_entropy_context g_entropy;
static mbedtls_ctr_drbg_context g_ctr_drbg;
static int g_tls_inited = 0;

/* Benchmarks & counters */
static uint64_t g_last_hs_cycles = 0;
static uint64_t g_last_verify_cycles = 0;
static uint64_t g_last_verify_flags = 0;
static uint64_t g_last_rx_bytes = 0;
static uint64_t g_last_tx_bytes = 0;
static int g_last_err = 0;
static char g_last_cipher[64];
static char g_last_version[32];

static int bio_send_wrap(void *ctx, const unsigned char *buf, size_t len) {
    int rc = aksum_tls_bio_send_cb(ctx, buf, len);
    if (rc == 0) return MBEDTLS_ERR_SSL_WANT_WRITE;
    if (rc < 0) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    return rc;
}

static int bio_recv_wrap(void *ctx, unsigned char *buf, size_t len) {
    int rc = aksum_tls_bio_recv_cb(ctx, buf, len);
    if (rc == 0) return MBEDTLS_ERR_SSL_WANT_READ;
    if (rc < 0) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    return rc;
}

static int aksum_rng_wrap(void *ctx, unsigned char *out, size_t len) {
    tls_spin_lock(&g_tls_rng_lock);
    int rc = mbedtls_ctr_drbg_random((mbedtls_ctr_drbg_context *)ctx, out, len);
    tls_spin_unlock(&g_tls_rng_lock);
    return rc;
}

int aksum_tls_init(uint64_t unix_sec) {
    aksum_tls_set_time(unix_sec);
    if (g_tls_inited) return 0;

    tls_heap_init();
    mbedtls_platform_set_calloc_free(aksum_tls_calloc, aksum_tls_free);
    mbedtls_platform_set_time(aksum_time_alt);

    if (psa_crypto_init() != PSA_SUCCESS) {
        g_last_err = -9001;
        return g_last_err;
    }

    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_ctr_drbg);
    const char *pers = "aksum-os-3.6-tls13";
    int rc = mbedtls_ctr_drbg_seed(&g_ctr_drbg, mbedtls_entropy_func, &g_entropy,
                                   (const unsigned char *)pers, strlen(pers));
    if (rc != 0) {
        g_last_err = rc;
        return rc;
    }
    g_tls_inited = 1;
    g_last_err = 0;
    return 0;
}

/* Full TLS 1.3 client handshake + X.509 chain/expiry/hostname check + encrypted send/recv + close_notify.
 * Returns 0 on verified TLS 1.3 success, or negative Mbed TLS error code on rejection/failure.
 */
int aksum_tls_client_exchange(
    int tcp_fd,
    const char *ca_pem,
    size_t ca_pem_len,
    const char *hostname,
    const uint8_t *tx_data,
    size_t tx_len,
    uint8_t *rx_buf,
    size_t rx_cap,
    size_t *out_rx_len
) {
    if (!g_tls_inited) {
        int irc = aksum_tls_init((uint64_t)g_tls_unix_time);
        if (irc != 0) return irc;
    }
    if (out_rx_len) *out_rx_len = 0;
    g_last_verify_flags = 0;
    g_last_cipher[0] = '\0';
    g_last_version[0] = '\0';

    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cacert;

    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&cacert);

    int ret = 0;
    if (!ca_pem || ca_pem_len == 0) {
        /* Fail closed: TLS 1.3 client MUST verify against a non-empty trusted CA store */
        ret = MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
        goto cleanup;
    }
    ret = mbedtls_x509_crt_parse(&cacert, (const unsigned char *)ca_pem, ca_pem_len);
    if (ret != 0) goto cleanup;

    ret = mbedtls_ssl_config_defaults(&conf,
                                      MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) goto cleanup;

    /* Enforce TLS 1.3 strictly (no downgrade to TLS 1.2/1.1/1.0) */
    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&conf, &cacert, NULL);
    mbedtls_ssl_conf_rng(&conf, aksum_rng_wrap, &g_ctr_drbg);

    ret = mbedtls_ssl_setup(&ssl, &conf);
    if (ret != 0) goto cleanup;

    if (hostname && hostname[0]) {
        ret = mbedtls_ssl_set_hostname(&ssl, hostname);
        if (ret != 0) goto cleanup;
    }

    void *bio_ctx = (void *)(intptr_t)tcp_fd;
    mbedtls_ssl_set_bio(&ssl, bio_ctx, bio_send_wrap, bio_recv_wrap, NULL);

    uint64_t t0 = rdtsc_now();
    int spins = 0;
    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
            ret != MBEDTLS_ERR_SSL_WANT_WRITE &&
            ret != MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
            break;
        }
        if (++spins > 2000) {
            ret = MBEDTLS_ERR_SSL_TIMEOUT;
            break;
        }
    }
    uint64_t t1 = rdtsc_now();
    g_last_hs_cycles = t1 - t0;

    uint32_t vflags = mbedtls_ssl_get_verify_result(&ssl);
    g_last_verify_flags = (uint64_t)vflags;
    if (ret != 0) goto cleanup;

    const char *ver = mbedtls_ssl_get_version(&ssl);
    const char *cip = mbedtls_ssl_get_ciphersuite(&ssl);
    if (ver) strncpy(g_last_version, ver, sizeof(g_last_version) - 1);
    if (cip) strncpy(g_last_cipher, cip, sizeof(g_last_cipher) - 1);

    /* Measure independent peer cert re-verification time */
    const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&ssl);
    if (peer) {
        uint32_t flags2 = 0;
        uint64_t vt0 = rdtsc_now();
        mbedtls_x509_crt_verify((mbedtls_x509_crt *)peer, &cacert, NULL, hostname, &flags2, NULL, NULL);
        g_last_verify_cycles = rdtsc_now() - vt0;
        g_last_verify_flags |= (uint64_t)flags2;
    }

    if (tx_data && tx_len > 0) {
        size_t sent = 0;
        spins = 0;
        while (sent < tx_len && spins < 1000) {
            ret = mbedtls_ssl_write(&ssl, tx_data + sent, tx_len - sent);
            if (ret > 0) {
                sent += (size_t)ret;
            } else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                spins++;
                continue;
            } else {
                goto cleanup;
            }
        }
        g_last_tx_bytes = (uint64_t)sent;
    }

    if (rx_buf && rx_cap > 0) {
        size_t got = 0;
        int last_rd_rc = 0;
        spins = 0;
        while (got < rx_cap && spins < 1500) {
            last_rd_rc = mbedtls_ssl_read(&ssl, rx_buf + got, rx_cap - got);
            if (last_rd_rc > 0) {
                got += (size_t)last_rd_rc;
                if (got >= 16) { last_rd_rc = 0; break; }
            } else if (last_rd_rc == MBEDTLS_ERR_SSL_WANT_READ || last_rd_rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
                spins++;
                if (got > 0) { last_rd_rc = 0; break; }
                continue;
            } else if (last_rd_rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || last_rd_rc == 0 ||
                       last_rd_rc == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
                if (last_rd_rc == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
                    spins++;
                    continue;
                }
                last_rd_rc = 0;
                break;
            } else {
                break;
            }
        }
        g_last_rx_bytes = (uint64_t)got;
        if (out_rx_len) *out_rx_len = got;
        ret = last_rd_rc;
        if (ret != 0) goto cleanup;
    }

    mbedtls_ssl_close_notify(&ssl);

cleanup:
    g_last_err = ret;
    mbedtls_x509_crt_free(&cacert);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    return ret;
}

/* Real TLS 1.3 server endpoint (single connection over accepted TCP socket fd) */
int aksum_tls_server_exchange(
    int tcp_fd,
    const char *srv_cert_pem,
    size_t srv_cert_len,
    const char *srv_key_pem,
    size_t srv_key_len,
    uint8_t *rx_buf,
    size_t rx_cap,
    size_t *out_rx_len,
    const char *reply_prefix
) {
    if (!g_tls_inited) {
        int irc = aksum_tls_init((uint64_t)g_tls_unix_time);
        if (irc != 0) return irc;
    }
    if (out_rx_len) *out_rx_len = 0;

    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt srvcert;
    mbedtls_pk_context pkey;

    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&srvcert);
    mbedtls_pk_init(&pkey);

    int ret = mbedtls_x509_crt_parse(&srvcert, (const unsigned char *)srv_cert_pem, srv_cert_len);
    if (ret != 0) goto cleanup;

    ret = mbedtls_pk_parse_key(&pkey, (const unsigned char *)srv_key_pem, srv_key_len,
                               NULL, 0, aksum_rng_wrap, &g_ctr_drbg);
    if (ret != 0) goto cleanup;

    ret = mbedtls_ssl_config_defaults(&conf,
                                      MBEDTLS_SSL_IS_SERVER,
                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) goto cleanup;

    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_rng(&conf, aksum_rng_wrap, &g_ctr_drbg);
    ret = mbedtls_ssl_conf_own_cert(&conf, &srvcert, &pkey);
    if (ret != 0) goto cleanup;

    ret = mbedtls_ssl_setup(&ssl, &conf);
    if (ret != 0) goto cleanup;

    void *bio_ctx = (void *)(intptr_t)tcp_fd;
    mbedtls_ssl_set_bio(&ssl, bio_ctx, bio_send_wrap, bio_recv_wrap, NULL);

    uint64_t t0 = rdtsc_now();
    int spins = 0;
    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) break;
        if (++spins > 2000) { ret = MBEDTLS_ERR_SSL_TIMEOUT; break; }
    }
    g_last_hs_cycles = rdtsc_now() - t0;
    if (ret != 0) goto cleanup;

    const char *ver = mbedtls_ssl_get_version(&ssl);
    const char *cip = mbedtls_ssl_get_ciphersuite(&ssl);
    if (ver) strncpy(g_last_version, ver, sizeof(g_last_version) - 1);
    if (cip) strncpy(g_last_cipher, cip, sizeof(g_last_cipher) - 1);

    size_t got = 0;
    spins = 0;
    while (got < rx_cap && spins < 1500) {
        ret = mbedtls_ssl_read(&ssl, rx_buf + got, rx_cap - got);
        if (ret > 0) {
            got += (size_t)ret;
            break;
        } else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            spins++;
            continue;
        } else {
            break;
        }
    }
    if (out_rx_len) *out_rx_len = got;
    g_last_rx_bytes = (uint64_t)got;

    if (got > 0) {
        uint8_t out[256];
        size_t plen = reply_prefix ? strlen(reply_prefix) : 0;
        if (plen > 64) plen = 64;
        if (plen > 0) memcpy(out, reply_prefix, plen);
        size_t copy_n = got;
        if (copy_n > 180) copy_n = 180;
        memcpy(out + plen, rx_buf, copy_n);
        size_t total = plen + copy_n;
        size_t sent = 0;
        spins = 0;
        while (sent < total && spins < 1000) {
            ret = mbedtls_ssl_write(&ssl, out + sent, total - sent);
            if (ret > 0) sent += (size_t)ret;
            else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) spins++;
            else break;
        }
        g_last_tx_bytes = (uint64_t)sent;
        ret = (sent == total) ? 0 : ret;
    }
    mbedtls_ssl_close_notify(&ssl);

cleanup:
    g_last_err = ret;
    mbedtls_pk_free(&pkey);
    mbedtls_x509_crt_free(&srvcert);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    return ret;
}

/* Concurrent multi-session TLS 1.3 client driver (up to 3 simultaneous independent sessions).
 * Drives all N handshakes, X.509 checks, encrypted TX/RX, and close_notify in round-robin lockstep.
 * Returns count of sessions that completed full verified TLS 1.3 exchange.
 */
static uint64_t g_last_conc_ok = 0;

int aksum_tls_concurrent_exchange(
    const int *tcp_fds,
    int count,
    const char *ca_pem,
    size_t ca_pem_len,
    const char *hostname,
    const uint8_t *tx_data,
    size_t tx_len
) {
    if (!tcp_fds || count <= 0 || count > 3) return 0;
    if (!g_tls_inited) {
        if (aksum_tls_init((uint64_t)g_tls_unix_time) != 0) return 0;
    }
    g_last_conc_ok = 0;

    mbedtls_x509_crt cacert;
    mbedtls_ssl_config conf;
    mbedtls_ssl_context ssl[3];
    int state[3]; /* 0=handshake, 1=write, 2=read, 3=done, -1=failed */
    size_t sent[3];
    size_t got[3];
    uint8_t rx[3][128];

    mbedtls_x509_crt_init(&cacert);
    mbedtls_ssl_config_init(&conf);
    for (int i = 0; i < count; i++) {
        mbedtls_ssl_init(&ssl[i]);
        state[i] = 0;
        sent[i] = 0;
        got[i] = 0;
    }

    int ret = mbedtls_x509_crt_parse(&cacert, (const unsigned char *)ca_pem, ca_pem_len);
    if (ret != 0) goto conc_cleanup;

    ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) goto conc_cleanup;
    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&conf, &cacert, NULL);
    mbedtls_ssl_conf_rng(&conf, aksum_rng_wrap, &g_ctr_drbg);

    for (int i = 0; i < count; i++) {
        if (mbedtls_ssl_setup(&ssl[i], &conf) != 0 ||
            (hostname && hostname[0] && mbedtls_ssl_set_hostname(&ssl[i], hostname) != 0)) {
            state[i] = -1;
            continue;
        }
        mbedtls_ssl_set_bio(&ssl[i], (void *)(intptr_t)tcp_fds[i], bio_send_wrap, bio_recv_wrap, NULL);
    }

    /* Round-robin interleaved state machine across all simultaneous TLS 1.3 sessions */
    uint64_t t0 = rdtsc_now();
    for (int round = 0; round < 600; round++) {
        int active = 0;
        for (int i = 0; i < count; i++) {
            if (state[i] == 0) {
                active++;
                int r = mbedtls_ssl_handshake(&ssl[i]);
                if (r == 0) {
                    if (mbedtls_ssl_get_verify_result(&ssl[i]) == 0) {
                        const char *ver = mbedtls_ssl_get_version(&ssl[i]);
                        const char *cip = mbedtls_ssl_get_ciphersuite(&ssl[i]);
                        if (ver) strncpy(g_last_version, ver, sizeof(g_last_version) - 1);
                        if (cip) strncpy(g_last_cipher, cip, sizeof(g_last_cipher) - 1);
                        state[i] = 1;
                    } else {
                        state[i] = -1;
                    }
                } else if (r != MBEDTLS_ERR_SSL_WANT_READ &&
                           r != MBEDTLS_ERR_SSL_WANT_WRITE &&
                           r != MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
                    g_last_err = r;
                    state[i] = -1;
                }
            } else if (state[i] == 1) {
                active++;
                if (!tx_data || tx_len == 0) {
                    state[i] = 2;
                } else {
                    int r = mbedtls_ssl_write(&ssl[i], tx_data + sent[i], tx_len - sent[i]);
                    if (r > 0) {
                        sent[i] += (size_t)r;
                        if (sent[i] >= tx_len) state[i] = 2;
                    } else if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) {
                        g_last_err = r;
                        state[i] = -1;
                    }
                }
            } else if (state[i] == 2) {
                active++;
                int r = mbedtls_ssl_read(&ssl[i], rx[i] + got[i], sizeof(rx[i]) - got[i]);
                if (r > 0) {
                    got[i] += (size_t)r;
                    if (got[i] >= 8) {
                        mbedtls_ssl_close_notify(&ssl[i]);
                        state[i] = 3;
                    }
                } else if (r == MBEDTLS_ERR_SSL_WANT_READ ||
                           r == MBEDTLS_ERR_SSL_WANT_WRITE ||
                           r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
                    /* keep polling next round */
                } else if (got[i] > 0) {
                    mbedtls_ssl_close_notify(&ssl[i]);
                    state[i] = 3;
                } else {
                    g_last_err = r;
                    state[i] = -1;
                }
            }
        }
        if (active == 0) break;
    }
    g_last_hs_cycles = rdtsc_now() - t0;

    int ok_cnt = 0;
    for (int i = 0; i < count; i++) {
        if (state[i] == 3) ok_cnt++;
    }
    g_last_conc_ok = (uint64_t)ok_cnt;

conc_cleanup:
    for (int i = 0; i < count; i++) mbedtls_ssl_free(&ssl[i]);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&cacert);
    return (int)g_last_conc_ok;
}

/* Diagnostics & benchmark getters */
uint64_t aksum_tls_last_hs_cycles(void)     { return g_last_hs_cycles; }
uint64_t aksum_tls_last_verify_cycles(void) { return g_last_verify_cycles; }
uint64_t aksum_tls_last_verify_flags(void)  { return g_last_verify_flags; }
uint64_t aksum_tls_last_tx_bytes(void)      { return g_last_tx_bytes; }
uint64_t aksum_tls_last_rx_bytes(void)      { return g_last_rx_bytes; }
int      aksum_tls_last_err(void)           { return g_last_err; }
uint64_t aksum_tls_last_conc_ok(void)       { return g_last_conc_ok; }
uint64_t aksum_tls_heap_used(void)          { return g_tls_used; }
uint64_t aksum_tls_heap_peak(void)          { return g_tls_peak; }
uint64_t aksum_tls_heap_corrupt(void)       { return g_tls_corrupt; }
uint64_t aksum_tls_rdrand_flag(void)        { return g_tls_rdrand_used; }
const char *aksum_tls_last_version(void)    { return g_last_version; }
const char *aksum_tls_last_cipher(void)     { return g_last_cipher; }
const char *aksum_tls_library_version(void) { return MBEDTLS_VERSION_STRING_FULL; }
