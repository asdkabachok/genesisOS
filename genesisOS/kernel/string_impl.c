/*
 * genesisOS — Мини-libc: string.c
 * Реализация строковых функций
 * Лицензия: MIT
 */

/* FIX: path changed - this file was copied from libc/ into kernel/ for in-kernel use */
#include <stdint.h>
#include <stddef.h>

void *memcpy(void *dest, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    /* Оптимизация: копирование 64-битными словами */
    size_t i;
    for (i = 0; i < (n / 8); i++) {
        ((uint64_t *)d)[i] = ((const uint64_t *)s)[i];
    }

    /* Копирование оставшихся байт */
    for (i = (n / 8) * 8; i < n; i++) {
        d[i] = s[i];
    }

    return dest;
}

void *memset(void *s, int c, size_t n) {
    unsigned char *p = (unsigned char *)s;
    unsigned char byte = (unsigned char)c;

    /* Оптимизация: заполнение 64-битными словами */
    uint64_t pattern = (uint64_t)byte;
    pattern |= pattern << 8;
    pattern |= pattern << 16;
    pattern |= pattern << 32;

    size_t i;
    for (i = 0; i < (n / 8); i++) {
        ((uint64_t *)p)[i] = pattern;
    }

    /* Заполнение оставшихся байт */
    for (i = (n / 8) * 8; i < n; i++) {
        p[i] = byte;
    }

    return s;
}

int memcmp(const void *s1, const void *s2, size_t n) {
    const unsigned char *p1 = (const unsigned char *)s1;
    const unsigned char *p2 = (const unsigned char *)s2;

    for (size_t i = 0; i < n; i++) {
        if (p1[i] != p2[i]) {
            return p1[i] - p2[i];
        }
    }

    return 0;
}

void *memmove(void *dest, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    if (d == s) return dest;

    /* Копирование с начала, если нет перекрытия или dest < src */
    if (d < s || d >= s + n) {
        for (size_t i = 0; i < n; i++) {
            d[i] = s[i];
        }
    } else {
        /* Копирование с конца при перекрытии */
        for (size_t i = n; i > 0; i--) {
            d[i - 1] = s[i - 1];
        }
    }

    return dest;
}

void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char *)s;
    unsigned char byte = (unsigned char)c;

    for (size_t i = 0; i < n; i++) {
        if (p[i] == byte) {
            return (void *)(p + i);
        }
    }

    return NULL;
}

size_t strlen(const char *s) {
    const char *p = s;
    while (*p) p++;
    return p - s;
}

size_t strnlen(const char *s, size_t maxlen) {
    size_t len = 0;
    while (len < maxlen && s[len]) {
        len++;
    }
    return len;
}

int strcmp(const char *s1, const char *s2) {
    while (*s1 && *s2) {
        if (*s1 != *s2) {
            return (unsigned char)*s1 - (unsigned char)*s2;
        }
        s1++;
        s2++;
    }
    return (unsigned char)*s1 - (unsigned char)*s2;
}

int strncmp(const char *s1, const char *s2, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (s1[i] == '\0' || s2[i] == '\0') {
            return (unsigned char)s1[i] - (unsigned char)s2[i];
        }
        if (s1[i] != s2[i]) {
            return (unsigned char)s1[i] - (unsigned char)s2[i];
        }
    }
    return 0;
}

char *strcpy(char *dest, const char *src) {
    char *p = dest;
    while (*src) {
        *p++ = *src++;
    }
    *p = '\0';
    return dest;
}

char *strncpy(char *dest, const char *src, size_t n) {
    size_t i;
    for (i = 0; i < n && src[i]; i++) {
        dest[i] = src[i];
    }
    for (; i < n; i++) {
        dest[i] = '\0';
    }
    return dest;
}

char *strcat(char *dest, const char *src) {
    char *p = dest;
    while (*p) p++;
    while (*src) {
        *p++ = *src++;
    }
    *p = '\0';
    return dest;
}

char *strncat(char *dest, const char *src, size_t n) {
    char *p = dest;
    while (*p) p++;
    size_t i;
    for (i = 0; i < n && src[i]; i++) {
        p[i] = src[i];
    }
    p[i] = '\0';
    return dest;
}

char *strchr(const char *s, int c) {
    char ch = (char)c;
    while (*s) {
        if (*s == ch) {
            return (char *)s;
        }
        s++;
    }
    return NULL;
}

char *strrchr(const char *s, int c) {
    char ch = (char)c;
    const char *found = NULL;
    while (*s) {
        if (*s == ch) {
            found = s;
        }
        s++;
    }
    return (char *)found;
}

char *strstr(const char *haystack, const char *needle) {
    if (!*needle) return (char *)haystack;

    while (*haystack) {
        const char *h = haystack;
        const char *n = needle;
        while (*h && *n && *h == *n) {
            h++;
            n++;
        }
        if (!*n) {
            return (char *)haystack;
        }
        haystack++;
    }

    return NULL;
}

/* Внутренний контекст для strtok */
static char *strtok_context = NULL;

char *strtok(char *s, const char *delim) {
    if (!s && !strtok_context) return NULL;

    if (s) {
        strtok_context = s;
    } else {
        s = strtok_context;
    }

    /* Пропуск разделителей в начале */
    while (*s && strchr(delim, *s)) {
        s++;
    }

    if (!*s) {
        strtok_context = NULL;
        return NULL;
    }

    char *start = s;

    /* Поиск следующего разделителя */
    while (*s && !strchr(delim, *s)) {
        s++;
    }

    if (*s) {
        *s = '\0';
        strtok_context = s + 1;
    } else {
        strtok_context = NULL;
    }

    return start;
}

char *strdup(const char *s) {
    size_t len = strlen(s) + 1;
    char *copy = (char *)malloc(len);
    if (copy) {
        memcpy(copy, s, len);
    }
    return copy;
}

size_t strspn(const char *s, const char *accept) {
    size_t count = 0;
    while (*s && strchr(accept, *s)) {
        count++;
        s++;
    }
    return count;
}

size_t strcspn(const char *s, const char *reject) {
    size_t count = 0;
    while (*s && !strchr(reject, *s)) {
        count++;
        s++;
    }
    return count;
}
