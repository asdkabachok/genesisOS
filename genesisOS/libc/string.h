/*
 * genesisOS — Мини-libc: string.h
 * Строковые функции для userspace
 * Лицензия: MIT
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

typedef uint8_t   u8;
typedef uint16_t  u16;
typedef uint32_t  u32;
typedef uint64_t  u64;

/* Копирование памяти */
void *memcpy(void *dest, const void *src, size_t n);

/* Заполнение памяти */
void *memset(void *s, int c, size_t n);

/* Сравнение памяти */
int memcmp(const void *s1, const void *s2, size_t n);

/* Перемещение памяти (с учетом перекрытия) */
void *memmove(void *dest, const void *src, size_t n);

/* Поиск байта в памяти */
void *memchr(const void *s, int c, size_t n);

/* Длина строки */
size_t strlen(const char *s);

/* Длина строки с ограничением */
size_t strnlen(const char *s, size_t maxlen);

/* Сравнение строк */
int strcmp(const char *s1, const char *s2);

/* Сравнение строк с ограничением */
int strncmp(const char *s1, const char *s2, size_t n);

/* Копирование строки */
char *strcpy(char *dest, const char *src);

/* Копирование строки с ограничением */
char *strncpy(char *dest, const char *src, size_t n);

/* Конкатенация строк */
char *strcat(char *dest, const char *src);

/* Конкатенация с ограничением */
char *strncat(char *dest, const char *src, size_t n);

/* Поиск символа в строке */
char *strchr(const char *s, int c);

/* Поиск символа с конца */
char *strrchr(const char *s, int c);

/* Поиск подстроки */
char *strstr(const char *haystack, const char *needle);

/* Разбиение строки */
char *strtok(char *s, const char *delim);

/* Дублирование строки */
char *strdup(const char *s);

/* Получение длины перед разбиением */
size_t strspn(const char *s, const char *accept);

/* Пропуск символов */
size_t strcspn(const char *s, const char *reject);
