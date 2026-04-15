/*
 * genesisOS — Мини-libc: stdio.c
 * Реализация функций ввода/вывода
 * Лицензия: MIT
 */

#include "stdio.h"
#include <stdarg.h>
#include <string.h>

/* Syscall номера для x86_64 */
#define SYS_WRITE  1
#define SYS_READ   0

/* Внутренняя функция syscall (реализуется в asm) */
extern long __syscall(long nr, long a1, long a2, long a3, long a4, long a5, long a6);

/* Вывод символа в поток */
static void __putchar(char c, int fd) {
    char buf[1] = {c};
    __syscall(SYS_WRITE, fd, (long)buf, 1, 0, 0, 0);
}

/* Вывод строки */
int puts(const char *s) {
    while (*s) {
        __putchar(*s++, stdout);
    }
    __putchar('\n', stdout);
    return 1;
}

int putchar(int c) {
    __putchar((char)c, stdout);
    return c;
}

int fputc(int c, FILE *stream) {
    __putchar((char)c, (int)(long)stream);
    return c;
}

int putc(int c, FILE *stream) {
    return fputc(c, stream);
}

/* Чтение символа */
int getchar(void) {
    char buf[1];
    long r = __syscall(SYS_READ, stdin, (long)buf, 1, 0, 0, 0);
    if (r > 0) {
        return (unsigned char)buf[0];
    }
    return EOF;
}

int fgetc(FILE *stream) {
    char buf[1];
    long r = __syscall(SYS_READ, (int)(long)stream, (long)buf, 1, 0, 0, 0);
    if (r > 0) {
        return (unsigned char)buf[0];
    }
    return EOF;
}

/* Вывод строки в буфер */
int puts(const char *s) {
    const char *p = s;
    while (*p) p++;
    /* Вывод через syscall */
    __syscall(SYS_WRITE, stdout, (long)s, p - s, 0, 0, 0);
    __putchar('\n', stdout);
    return 1;
}

/* Вспомогательная функция: вывод числа в указанную систему счисления */
static int __print_number(char *buf, unsigned long long n, int base, int uppercase) {
    const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[32];
    int i = 0, j;

    if (n == 0) {
        tmp[i++] = '0';
    } else {
        while (n > 0) {
            tmp[i++] = digits[n % base];
            n /= base;
        }
    }

    /* Переворот строки */
    for (j = 0; j < i; j++) {
        buf[j] = tmp[i - 1 - j];
    }
    buf[j] = '\0';

    return i;
}

/* Вспомогательная функция: вывод форматированного числа */
static int __format_number(char **buf, char *buf_end, unsigned long long num,
                          int base, int sign, int width, int pad_zero, int uppercase) {
    char tmp[32];
    int len, pad;

    if (sign && (long long)num < 0) {
        *(*buf)++ = '-';
        num = (unsigned long long)(-(long long)num);
    }

    len = __print_number(tmp, num, base, uppercase);

    pad = width - len;
    if (pad < 0) pad = 0;

    while (pad-- > 0) {
        *(*buf)++ = pad_zero ? '0' : ' ';
    }

    for (int i = 0; i < len && *buf < buf_end; i++) {
        *(*buf)++ = tmp[i];
    }

    return 0;
}

/* Основная функция printf */
int vprintf(const char *format, va_list args) {
    char buffer[1024];
    char *buf = buffer;
    char *buf_end = buffer + sizeof(buffer) - 1;

    while (*format && buf < buf_end) {
        if (*format == '%' && format[1]) {
            format++;

            /* Флаги */
            int width = 0;
            int pad_zero = 0;
            int uppercase = 0;

            /* Обработка флагов */
            while (*format) {
                if (*format == '0') {
                    pad_zero = 1;
                    format++;
                } else if (*format >= '1' && *format <= '9') {
                    width = 0;
                    while (*format >= '0' && *format <= '9') {
                        width = width * 10 + (*format - '0');
                        format++;
                    }
                    break;
                } else {
                    break;
                }
            }

            /* Спецификатор формата */
            switch (*format) {
                case 'c': {
                    char c = (char)va_arg(args, int);
                    *buf++ = c;
                    break;
                }
                case 's': {
                    const char *s = va_arg(args, const char *);
                    if (!s) s = "(null)";
                    while (*s && buf < buf_end) {
                        *buf++ = *s++;
                    }
                    break;
                }
                case 'd':
                case 'i': {
                    long long d = va_arg(args, int);
                    __format_number(&buf, buf_end, (unsigned long long)d, 10, 1, width, pad_zero, 0);
                    break;
                }
                case 'u': {
                    unsigned int u = va_arg(args, unsigned int);
                    __format_number(&buf, buf_end, u, 10, 0, width, pad_zero, 0);
                    break;
                }
                case 'x':
                    uppercase = 0;
                    /* fall through */
                case 'X': {
                    unsigned long x = va_arg(args, unsigned long);
                    __format_number(&buf, buf_end, x, 16, 0, width, pad_zero, uppercase);
                    break;
                }
                case 'p': {
                    void *p = va_arg(args, void *);
                    *buf++ = '0';
                    *buf++ = 'x';
                    __format_number(&buf, buf_end, (unsigned long)p, 16, 0, 8, 1, 0);
                    break;
                }
                case '%':
                    *buf++ = '%';
                    break;
                default:
                    *buf++ = '%';
                    if (*format) *buf++ = *format;
                    break;
            }
            format++;
        } else {
            *buf++ = *format++;
        }
    }

    *buf = '\0';

    /* Вывод через syscall */
    __syscall(SYS_WRITE, stdout, (long)buffer, buf - buffer, 0, 0, 0);

    return buf - buffer;
}

/* printf с переменным количеством аргументов */
int printf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    int ret = vprintf(format, args);
    va_end(args);
    return ret;
}

/* sprintf - вывод в строку */
int sprintf(char *str, const char *format, ...) {
    va_list args;
    va_start(args, format);

    char buffer[1024];
    char *buf = buffer;
    char *buf_end = buffer + sizeof(buffer) - 1;

    while (*format && buf < buf_end) {
        if (*format == '%' && format[1]) {
            format++;

            int width = 0;
            int pad_zero = 0;

            while (*format) {
                if (*format == '0') {
                    pad_zero = 1;
                    format++;
                } else if (*format >= '1' && *format <= '9') {
                    width = 0;
                    while (*format >= '0' && *format <= '9') {
                        width = width * 10 + (*format - '0');
                        format++;
                    }
                    break;
                } else {
                    break;
                }
            }

            switch (*format) {
                case 'c': {
                    char c = (char)va_arg(args, int);
                    *buf++ = c;
                    break;
                }
                case 's': {
                    const char *s = va_arg(args, const char *);
                    if (!s) s = "(null)";
                    while (*s) *buf++ = *s++;
                    break;
                }
                case 'd':
                case 'i': {
                    int d = va_arg(args, int);
                    __format_number(&buf, buf_end, (unsigned long long)d, 10, 1, width, pad_zero, 0);
                    break;
                }
                case 'u': {
                    unsigned int u = va_arg(args, unsigned int);
                    __format_number(&buf, buf_end, u, 10, 0, width, pad_zero, 0);
                    break;
                }
                case 'x':
                case 'X': {
                    unsigned long x = va_arg(args, unsigned long);
                    __format_number(&buf, buf_end, x, 16, 0, width, pad_zero, (*format == 'X'));
                    break;
                }
                case 'p': {
                    void *p = va_arg(args, void *);
                    *buf++ = '0';
                    *buf++ = 'x';
                    __format_number(&buf, buf_end, (unsigned long)p, 16, 0, 8, 1, 0);
                    break;
                }
                default:
                    *buf++ = *format;
                    break;
            }
            format++;
        } else {
            *buf++ = *format++;
        }
    }

    *buf = '\0';

    /* Копируем в выходную строку */
    strcpy(str, buffer);

    va_end(args);
    return buf - buffer;
}

/* snprintf с ограничением длины */
int snprintf(char *str, size_t size, const char *format, ...) {
    if (size == 0) return 0;

    va_list args;
    va_start(args, format);

    char buffer[1024];
    char *buf = buffer;
    char *buf_end = buffer + sizeof(buffer) - 1;

    while (*format && buf < buf_end) {
        if (*format == '%' && format[1]) {
            format++;

            int width = 0;
            int pad_zero = 0;

            while (*format) {
                if (*format == '0') {
                    pad_zero = 1;
                    format++;
                } else if (*format >= '1' && *format <= '9') {
                    width = 0;
                    while (*format >= '0' && *format <= '9') {
                        width = width * 10 + (*format - '0');
                        format++;
                    }
                    break;
                } else {
                    break;
                }
            }

            switch (*format) {
                case 'c': {
                    char c = (char)va_arg(args, int);
                    *buf++ = c;
                    break;
                }
                case 's': {
                    const char *s = va_arg(args, const char *);
                    if (!s) s = "(null)";
                    while (*s && buf < buf_end) *buf++ = *s++;
                    break;
                }
                case 'd':
                case 'i': {
                    int d = va_arg(args, int);
                    __format_number(&buf, buf_end, (unsigned long long)d, 10, 1, width, pad_zero, 0);
                    break;
                }
                case 'u': {
                    unsigned int u = va_arg(args, unsigned int);
                    __format_number(&buf, buf_end, u, 10, 0, width, pad_zero, 0);
                    break;
                }
                case 'x':
                case 'X': {
                    unsigned long x = va_arg(args, unsigned long);
                    __format_number(&buf, buf_end, x, 16, 0, width, pad_zero, (*format == 'X'));
                    break;
                }
                case 'p': {
                    void *p = va_arg(args, void *);
                    *buf++ = '0';
                    *buf++ = 'x';
                    __format_number(&buf, buf_end, (unsigned long)p, 16, 0, 8, 1, 0);
                    break;
                }
                default:
                    *buf++ = *format;
                    break;
            }
            format++;
        } else {
            *buf++ = *format++;
        }
    }

    *buf = '\0';

    size_t len = strlen(buffer);
    if (len >= size) {
        len = size - 1;
    }
    memcpy(str, buffer, len);
    str[len] = '\0';

    va_end(args);
    return len;
}

/* Заглушки для файловых операций */
int fputc(int c, FILE *stream) {
    (void)stream;
    __putchar((char)c, 1);
    return c;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream) {
    (void)stream;
    size_t total = size * nmemb;
    __syscall(SYS_WRITE, 1, (long)ptr, total, 0, 0, 0);
    return nmemb;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream) {
    (void)stream;
    size_t total = size * nmemb;
    long r = __syscall(SYS_READ, 0, (long)ptr, total, 0, 0, 0);
    return r > 0 ? r / size : 0;
}

/* Заглушки для файловых функций */
FILE *fopen(const char *pathname, const char *mode) {
    (void)pathname;
    (void)mode;
    return NULL;
}

int fclose(FILE *stream) {
    (void)stream;
    return 0;
}

int fflush(FILE *stream) {
    (void)stream;
    return 0;
}

int fseek(FILE *stream, long offset, int whence) {
    (void)stream;
    (void)offset;
    (void)whence;
    return -1;
}

long ftell(FILE *stream) {
    (void)stream;
    return -1;
}

void rewind(FILE *stream) {
    (void)stream;
}

/* scanf - базовая реализация */
int scanf(const char *format, ...) {
    char buffer[256];
    int n = 0;

    /* Читаем строку */
    int i = 0;
    while (i < 255) {
        long r = __syscall(SYS_READ, 0, (long)(buffer + i), 1, 0, 0, 0);
        if (r <= 0) break;
        if (buffer[i] == '\n' || buffer[i] == '\r') break;
        i++;
    }
    buffer[i] = '\0';

    va_list args;
    va_start(args, format);

    int result = 0;
    int pos = 0;

    while (*format && buffer[pos]) {
        if (*format == '%' && format[1]) {
            format++;

            if (*format == 'd') {
                int *d = va_arg(args, int *);
                int sign = 1;
                int val = 0;

                if (buffer[pos] == '-') {
                    sign = -1;
                    pos++;
                }

                while (buffer[pos] >= '0' && buffer[pos] <= '9') {
                    val = val * 10 + (buffer[pos] - '0');
                    pos++;
                }

                *d = val * sign;
                result++;
            } else if (*format == 's') {
                char *s = va_arg(args, char *);
                while (buffer[pos] == ' ') pos++;
                while (buffer[pos] && buffer[pos] != ' ' && buffer[pos] != '\n') {
                    *s++ = buffer[pos++];
                }
                *s = '\0';
                result++;
            } else if (*format == 'c') {
                char *c = va_arg(args, char *);
                *c = buffer[pos++];
                result++;
            }
            format++;
        } else {
            if (*format == buffer[pos]) {
                format++;
                pos++;
            } else {
                break;
            }
        }
    }

    va_end(args);
    return result;
}

int fscanf(FILE *stream, const char *format, ...) {
    (void)stream;
    return scanf(format, /* va_list */ ((va_list)&format + sizeof(const char *)));
}

int sscanf(const char *str, const char *format, ...) {
    (void)str;
    (void)format;
    return 0;
}

void perror(const char *s) {
    if (s) {
        printf("%s: ", s);
    }
    printf("Unknown error\n");
}

int feof(FILE *stream) {
    (void)stream;
    return 0;
}

int ferror(FILE *stream) {
    (void)stream;
    return 0;
}

void clearerr(FILE *stream) {
    (void)stream;
}

void __stdio_init(void) {
    /* Инициализация стандартных потоков */
}
