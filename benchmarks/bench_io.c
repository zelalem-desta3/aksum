#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    const char *path = "/tmp/aksum_bench_io_c.txt";
    const char *line = "aksum-2.0-benchmark-line-0123456789\n";
    size_t llen = strlen(line);
    size_t total = 4000 * llen;
    char *buf = (char *)malloc(total + 1);
    for (int i = 0; i < 4000; i++) memcpy(buf + (size_t)i * llen, line, llen);
    buf[total] = '\0';
    FILE *fw = fopen(path, "wb");
    fwrite(buf, 1, total, fw);
    fclose(fw);
    FILE *fr = fopen(path, "rb");
    fseek(fr, 0, SEEK_END);
    long sz = ftell(fr);
    rewind(fr);
    char *rb = (char *)malloc((size_t)sz + 1);
    size_t got = fread(rb, 1, (size_t)sz, fr);
    fclose(fr);
    remove(path);
    printf("%zu\n", got);
    free(buf);
    free(rb);
    return 0;
}
