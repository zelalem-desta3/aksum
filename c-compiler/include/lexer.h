#ifndef AKSUM_LEXER_H
#define AKSUM_LEXER_H

#include "diag.h"
#include "token.h"
#include <stdbool.h>
#include <stddef.h>

bool lexer_tokenize(const char *raw_utf8, size_t raw_len, TokenList *out_tokens,
                    DiagList *diags, char **out_normalized_buf);

#endif
