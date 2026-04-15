/*
 * genesisOS — Мини-libc: stdlib.h
 * Функции стандартной библиотеки для userspace
 * Лицензия: MIT
 */

#pragma once

#include <stddef.h>

/* Управление памятью */
void *malloc(size_t size);
void free(void *ptr);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);

/* Утилиты */
void exit(int status);
void abort(void);
int atexit(void (*function)(void));
void *atexit_register(void (*function)(void));

/* Числовые утилиты */
int atoi(const char *nptr);
long atol(const char *nptr);
long long atoll(const char *nptr);
double atof(const char *nptr);

int rand(void);
void srand(unsigned int seed);

/* Сортировка */
void qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void *, const void *));

/* Бинарный поиск */
void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *));

/* Разбиение строки (расширенное) */
char *strdup(const char *s);
char *strndup(const char *s, size_t n);

/* Окружение */
char *getenv(const char *name);
int setenv(const char *name, const char *value, int overwrite);
int unsetenv(const char *name);

/* Система */
void system(const char *command);

/* Разное */
void *memalign(size_t alignment, size_t size);
int posix_memalign(void **memptr, size_t alignment, size_t size);
