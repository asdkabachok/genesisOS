/*
 * genesisOS — Мини-libc: stdio.h
 * Функции ввода/вывода для userspace
 * Лицензия: MIT
 */

#pragma once

#include <stddef.h>

/* Стандартные потоки */
#define stdin  0
#define stdout 1
#define stderr 2

/* Файловые дескрипторы */
typedef int FILE;
#define FILE_MAX 16

/* Форматированный вывод */
int printf(const char *format, ...);
int sprintf(char *str, const char *format, ...);
int snprintf(char *str, size_t size, const char *format, ...);

/* Символьный ввод/вывод */
int putchar(int c);
int puts(const char *s);
int putc(int c, FILE *stream);
int fputc(int c, FILE *stream);
int getchar(void);
int fgetc(FILE *stream);

/* Чтение/запись */
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);

/* Файловые операции */
FILE *fopen(const char *pathname, const char *mode);
int fclose(FILE *stream);
int fflush(FILE *stream);

/* Позиционирование */
int fseek(FILE *stream, long offset, int whence);
long ftell(FILE *stream);
void rewind(FILE *stream);

/* Форматированный ввод */
int scanf(const char *format, ...);
int fscanf(FILE *stream, const char *format, ...);
int sscanf(const char *str, const char *format, ...);

/* Утилиты */
void perror(const char *s);
int feof(FILE *stream);
int ferror(FILE *stream);
void clearerr(FILE *stream);

/* Внутренние функции для работы с буфером */
void __stdio_init(void);
int __stdio_write(int fd, const char *buf, size_t len);
int __stdio_read(int fd, char *buf, size_t len);
