#ifndef AKSUM_SHA256_H
#define AKSUM_SHA256_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    size_t datalen;
} AksumSha256;

void aksum_sha256_init(AksumSha256 *ctx);
void aksum_sha256_update(AksumSha256 *ctx, const uint8_t *data, size_t len);
void aksum_sha256_final(AksumSha256 *ctx, uint8_t hash[32]);
void aksum_sha256_hex(const uint8_t *data, size_t len, char out_hex[65]);
bool aksum_sha256_file_hex(const char *path, char out_hex[65]);

#endif
