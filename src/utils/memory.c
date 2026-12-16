#include "internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void sd_out_of_memory(void)
{
    static const char msg[] = "FossDive: fatal: out of memory\n";
    ssize_t ignored = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)ignored;
    abort();
}

void *sd_malloc(size_t size)
{
    void *ptr = malloc(size == 0 ? 1 : size);
    if (ptr == NULL) {
        sd_out_of_memory();
    }
    return ptr;
}

void *sd_calloc(size_t count, size_t size)
{
    if (count != 0 && size > SIZE_MAX / count) {
        sd_out_of_memory();
    }
    void *ptr = calloc(count == 0 ? 1 : count, size == 0 ? 1 : size);
    if (ptr == NULL) {
        sd_out_of_memory();
    }
    return ptr;
}

void *sd_realloc(void *ptr, size_t size)
{
    void *out = realloc(ptr, size == 0 ? 1 : size);
    if (out == NULL) {
        sd_out_of_memory();
    }
    return out;
}

char *sd_strdup(const char *text)
{
    if (text == NULL) {
        return NULL;
    }
    size_t len = strlen(text);
    char *copy = sd_malloc(len + 1);
    memcpy(copy, text, len + 1);
    return copy;
}

char *sd_strndup(const char *text, size_t length)
{
    char *copy = sd_malloc(length + 1);
    if (length > 0) {
        memcpy(copy, text, length);
    }
    copy[length] = '\0';
    return copy;
}
