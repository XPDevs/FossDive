#include "internal.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

size_t sd_strlcpy(char *dst, const char *src, size_t size)
{
    size_t src_len = strlen(src);
    if (size > 0) {
        size_t copy = src_len >= size ? size - 1 : src_len;
        if (copy > 0) {
            memcpy(dst, src, copy);
        }
        dst[copy] = '\0';
    }
    return src_len;
}

size_t sd_strlcat(char *dst, const char *src, size_t size)
{
    size_t dst_len = strnlen(dst, size);
    if (dst_len == size) {
        return size + strlen(src);
    }
    size_t src_len = strlen(src);
    size_t space = size - dst_len - 1;
    size_t copy = src_len < space ? src_len : space;
    if (copy > 0) {
        memcpy(dst + dst_len, src, copy);
    }
    dst[dst_len + copy] = '\0';
    return dst_len + src_len;
}

int sd_strcasecmp_ascii(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return a == b ? 0 : (a == NULL ? -1 : 1);
    }
    while (*a != '\0' && *b != '\0') {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) {
            return ca - cb;
        }
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

void sd_trim(char *text)
{
    if (text == NULL) {
        return;
    }
    char *start = text;
    while (*start != '\0' && isspace((unsigned char)*start)) {
        start++;
    }
    if (start != text) {
        memmove(text, start, strlen(start) + 1);
    }
    size_t len = strlen(text);
    while (len > 0 && isspace((unsigned char)text[len - 1])) {
        text[--len] = '\0';
    }
}

bool sd_parse_int_strict(const char *text, int *out)
{
    if (text == NULL || out == NULL || text[0] == '\0') {
        return false;
    }
    if (isspace((unsigned char)text[0])) {
        return false;
    }
    errno = 0;
    char *end = NULL;
    long long value = strtoll(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0') {
        return false;
    }
    if (value < INT_MIN || value > INT_MAX) {
        return false;
    }
    *out = (int)value;
    return true;
}

bool sd_parse_int_range(const char *text, int minimum, int maximum, int *out)
{
    int value = 0;
    if (!sd_parse_int_strict(text, &value)) {
        return false;
    }
    if (value < minimum || value > maximum) {
        return false;
    }
    *out = value;
    return true;
}

bool sd_parse_double_strict(const char *text, double *out)
{
    if (text == NULL || out == NULL || text[0] == '\0' || isspace((unsigned char)text[0])) {
        return false;
    }
    errno = 0;
    char *end = NULL;
    double value = strtod(text, &end);
    if (errno != 0 || end == text || *end != '\0' || !isfinite(value)) {
        return false;
    }
    *out = value;
    return true;
}

size_t sd_utf8_decode(const char *text, size_t length, uint32_t *out)
{
    if (text == NULL || length == 0) {
        return 0;
    }
    const unsigned char *s = (const unsigned char *)text;
    unsigned char b0 = s[0];
    uint32_t cp = 0;
    size_t need = 0;

    if (b0 < 0x80) {
        if (out != NULL) {
            *out = b0;
        }
        return 1;
    } else if (b0 >= 0xC2 && b0 <= 0xDF) {
        need = 2;
        cp = (uint32_t)(b0 & 0x1F);
    } else if (b0 >= 0xE0 && b0 <= 0xEF) {
        need = 3;
        cp = (uint32_t)(b0 & 0x0F);
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
        need = 4;
        cp = (uint32_t)(b0 & 0x07);
    } else {
        return 0;
    }

    if (length < need) {
        return 0;
    }
    for (size_t i = 1; i < need; i++) {
        unsigned char b = s[i];
        if ((b & 0xC0) != 0x80) {
            return 0;
        }
        cp = (cp << 6) | (uint32_t)(b & 0x3F);
    }

    if (need == 3) {
        if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return 0;
        }
    } else if (need == 4) {
        if (cp < 0x10000 || cp > 0x10FFFF) {
            return 0;
        }
    }
    if (out != NULL) {
        *out = cp;
    }
    return need;
}

bool sd_utf8_validate(const char *text, size_t length)
{
    if (text == NULL) {
        return false;
    }
    size_t i = 0;
    while (i < length) {
        size_t n = sd_utf8_decode(text + i, length - i, NULL);
        if (n == 0) {
            return false;
        }
        i += n;
    }
    return true;
}

size_t sd_utf8_count(const char *text)
{
    if (text == NULL) {
        return 0;
    }
    size_t length = strlen(text);
    size_t i = 0;
    size_t count = 0;
    while (i < length) {
        size_t n = sd_utf8_decode(text + i, length - i, NULL);
        if (n == 0) {
            break;
        }
        i += n;
        count++;
    }
    return count;
}

size_t sd_utf8_encode(uint32_t cp, char out[5])
{
    if (cp <= 0x7F) {
        out[0] = (char)cp;
        out[1] = '\0';
        return 1;
    }
    if (cp <= 0x7FF) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = '\0';
        return 2;
    }
    if (cp <= 0xFFFF) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        out[3] = '\0';
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    out[4] = '\0';
    return 4;
}

char *sd_strdup_printf(const char *fmt, ...)
{
    if (fmt == NULL) {
        return sd_strdup("");
    }
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);

    char *out = NULL;
    if (needed >= 0) {
        out = sd_malloc((size_t)needed + 1);
        (void)vsnprintf(out, (size_t)needed + 1, fmt, args);
    } else {
        out = sd_strdup("");
    }
    va_end(args);
    return out;
}

char *sd_utf8_sanitize_copy(const char *text, size_t length)
{
    char *out = sd_malloc(length + 1);
    size_t written = 0;
    size_t i = 0;
    if (text == NULL) {
        out[0] = '\0';
        return out;
    }

    while (i < length) {
        uint32_t cp = 0;
        size_t n = sd_utf8_decode(text + i, length - i, &cp);
        if (n == 0) {
            out[written++] = '?';
            i++;
            continue;
        }
        i += n;
        if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) {
            out[written++] = ' ';
            continue;
        }
        char encoded[5];
        size_t enc_len = sd_utf8_encode(cp, encoded);
        if (written + enc_len > length) {
            break;
        }
        memcpy(out + written, encoded, enc_len);
        written += enc_len;
    }
    out[written] = '\0';
    return out;
}
