#ifndef AKSUM_LIBC_PROTOS_H
#define AKSUM_LIBC_PROTOS_H

#include <stddef.h>
#include <stdarg.h>

int aksum_snprintf(char *buf, size_t size, const char *fmt, ...);
int aksum_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);

#endif /* AKSUM_LIBC_PROTOS_H */
