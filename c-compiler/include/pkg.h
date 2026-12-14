#ifndef AKSUM_PKG_H
#define AKSUM_PKG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int pkg_cmd_dispatch(int argc, char **argv);
bool pkg_http_decode_chunked(const uint8_t *in, size_t in_len, uint8_t **out_buf, size_t *out_len);
bool pkg_select_registry_version(const char *meta_json, const char *preferred_ver,
                                 char *out_ver, size_t cap, bool *out_any_yanked);

#endif
