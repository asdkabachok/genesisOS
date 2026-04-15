/*
 * genesisOS — Мини-libc: stdlib.c
 * Реализация функций стандартной библиотеки
 * Лицензия: MIT
 */

#include "stdlib.h"
#include <string.h>

/* Syscall номера */
#define SYS_BRK     12
#define SYS_EXIT    60

/* Внутренняя функция syscall */
extern long __syscall(long nr, long a1, long a2, long a3, long a4, long a5, long a6);

/* Структура блока памяти */
typedef struct block {
    size_t size;
    struct block *next;
    int free;
} block_t;

#define BLOCK_HEADER_SIZE sizeof(block_t)
#define MIN_BLOCK_SIZE 16

/* Начало кучи */
static void *heap_start = NULL;
static void *heap_end = NULL;
static block_t *free_list = NULL;

/* Инициализация кучи */
static void __heap_init(void) {
    if (heap_start) return;

    /* Получаем начало кучи через brk */
    long brk = __syscall(SYS_BRK, 0, 0, 0, 0, 0, 0);
    if (brk == 0) {
        /* Если brk не работает, используем фиксированный адрес */
        heap_start = (void *)0x10000000;
        heap_end = heap_start;
    } else {
        heap_start = (void *)brk;
        heap_end = heap_start;
    }

    /* Создаем начальный свободный блок */
    free_list = (block_t *)heap_start;
    free_list->size = 4096 - BLOCK_HEADER_SIZE;
    free_list->next = NULL;
    free_list->free = 1;

    heap_end = (char *)heap_start + 4096;
}

/* Расширение кучи */
static void *__expand_heap(size_t size) {
    size = (size + 4095) & ~4095;  /* Выравнивание на страницу */

    long new_brk = __syscall(SYS_BRK, (long)((char *)heap_end + size), 0, 0, 0, 0, 0);
    if (new_brk == 0) {
        return NULL;
    }

    void *old_end = heap_end;
    heap_end = (void *)new_brk;

    return old_end;
}

/* Основная функция выделения памяти */
void *malloc(size_t size) {
    if (size == 0) return NULL;

    /* Инициализация кучи при первом вызове */
    if (!heap_start) {
        __heap_init();
    }

    /* Выравнивание размера */
    size = (size + 7) & ~7;

    /* Поиск подходящего блока в списке свободных блоков */
    block_t *prev = NULL;
    block_t *current = free_list;

    while (current) {
        if (current->free && current->size >= size) {
            /* Нашли подходящий блок */

            /* Проверяем, можно ли разделить блок */
            if (current->size >= size + BLOCK_HEADER_SIZE + MIN_BLOCK_SIZE) {
                /* Разделяем блок */
                block_t *new_block = (block_t *)((char *)current + BLOCK_HEADER_SIZE + size);
                new_block->size = current->size - size - BLOCK_HEADER_SIZE;
                new_block->next = current->next;
                new_block->free = 1;

                current->size = size;
                current->next = new_block;
            }

            current->free = 0;

            /* Удаляем из списка свободных */
            if (prev) {
                prev->next = current->next;
            } else {
                free_list = current->next;
            }

            return (char *)current + BLOCK_HEADER_SIZE;
        }

        prev = current;
        current = current->next;
    }

    /* Нет подходящего блока - расширяем кучу */
    size_t needed = size + BLOCK_HEADER_SIZE + MIN_BLOCK_SIZE;
    void *new_mem = __expand_heap(needed);
    if (!new_mem) return NULL;

    block_t *new_block = (block_t *)new_mem;
    new_block->size = size;
    new_block->next = NULL;
    new_block->free = 0;

    return (char *)new_block + BLOCK_HEADER_SIZE;
}

/* Освобождение памяти */
void free(void *ptr) {
    if (!ptr) return;

    block_t *block = (block_t *)((char *)ptr - BLOCK_HEADER_SIZE);
    block->free = 1;

    /* Пытаемся объединить с соседними свободными блоками */
    block_t *current = free_list;

    while (current) {
        if (current->free && block->free) {
            /* Проверяем, являются ли блоки соседними */
            if ((char *)current + BLOCK_HEADER_SIZE + current->size == (char *)block) {
                /* Объединяем */
                current->size += BLOCK_HEADER_SIZE + block->size;
                current->next = block->next;
                block = current;
            } else if ((char *)block + BLOCK_HEADER_SIZE + block->size == (char *)current) {
                /* Объединяем в обратном порядке */
                block->size += BLOCK_HEADER_SIZE + current->size;
                block->next = current->next;
                if (free_list == current) {
                    free_list = block;
                }
                current = block;
            }
        }
        current = current->next;
    }

    /* Добавляем в список свободных */
    block->next = free_list;
    free_list = block;
}

/* Выделение с обнулением */
void *calloc(size_t nmemb, size_t size) {
    size_t total = nmemb * size;
    void *ptr = malloc(total);
    if (ptr) {
        memset(ptr, 0, total);
    }
    return ptr;
}

/* Перевыделение памяти */
void *realloc(void *ptr, size_t size) {
    if (!ptr) {
        return malloc(size);
    }

    if (size == 0) {
        free(ptr);
        return NULL;
    }

    block_t *old_block = (block_t *)((char *)ptr - BLOCK_HEADER_SIZE);

    /* Если новый размер меньше старого - просто уменьшаем */
    if (size <= old_block->size) {
        return ptr;
    }

    /* Выделяем новый блок */
    void *new_ptr = malloc(size);
    if (!new_ptr) {
        return NULL;
    }

    /* Копируем старые данные */
    memcpy(new_ptr, ptr, old_block->size);

    /* Освобождаем старый блок */
    free(ptr);

    return new_ptr;
}

/* Выход из программы */
void exit(int status) {
    __syscall(SYS_EXIT, status, 0, 0, 0, 0, 0);
    while (1);  /* Бесконечный цикл, если exit не сработает */
}

/* Аварийное завершение */
void abort(void) {
    /* SIGABRT */
    exit(1);
}

/* Числовые утилиты */
int atoi(const char *nptr) {
    int result = 0;
    int sign = 1;

    while (*nptr == ' ' || *nptr == '\t') nptr++;

    if (*nptr == '-') {
        sign = -1;
        nptr++;
    }

    while (*nptr >= '0' && *nptr <= '9') {
        result = result * 10 + (*nptr - '0');
        nptr++;
    }

    return result * sign;
}

long atol(const char *nptr) {
    long result = 0;
    int sign = 1;

    while (*nptr == ' ' || *nptr == '\t') nptr++;

    if (*nptr == '-') {
        sign = -1;
        nptr++;
    }

    while (*nptr >= '0' && *nptr <= '9') {
        result = result * 10 + (*nptr - '0');
        nptr++;
    }

    return result * sign;
}

long long atoll(const char *nptr) {
    long long result = 0;
    int sign = 1;

    while (*nptr == ' ' || *nptr == '\t') nptr++;

    if (*nptr == '-') {
        sign = -1;
        nptr++;
    }

    while (*nptr >= '0' && *nptr <= '9') {
        result = result * 10 + (*nptr - '0');
        nptr++;
    }

    return result * sign;
}

double atof(const char *nptr) {
    double result = 0.0;
    double fraction = 0.1;
    int sign = 1;

    while (*nptr == ' ' || *nptr == '\t') nptr++;

    if (*nptr == '-') {
        sign = -1;
        nptr++;
    }

    while (*nptr >= '0' && *nptr <= '9') {
        result = result * 10.0 + (*nptr - '0');
        nptr++;
    }

    if (*nptr == '.') {
        nptr++;
        while (*nptr >= '0' && *nptr <= '9') {
            result += fraction * (*nptr - '0');
            fraction *= 0.1;
            nptr++;
        }
    }

    return result * sign;
}

/* Простой генератор случайных чисел */
static unsigned int next_rand = 1;

int rand(void) {
    next_rand = next_rand * 1103515245 + 12345;
    return (next_rand >> 16) & 0x7FFF;
}

void srand(unsigned int seed) {
    next_rand = seed;
}

/* qsort - быстрая сортировка */
static void __swap(char *a, char *b, size_t size) {
    char tmp;
    for (size_t i = 0; i < size; i++) {
        tmp = a[i];
        a[i] = b[i];
        b[i] = tmp;
    }
}

static char *__partition(char *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *)) {
    char *pivot = base + (nmemb - 1) * size;
    size_t i = 0;

    for (size_t j = 0; j < nmemb - 1; j++) {
        if (compar(base + j * size, pivot) < 0) {
            __swap(base + i * size, base + j * size, size);
            i++;
        }
    }

    __swap(base + i * size, pivot, size);
    return base + i * size;
}

void qsort(void *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *)) {
    if (nmemb <= 1) return;

    char *b = (char *)base;
    size_t pivot_idx = nmemb / 2;

    /* Перемещаем pivot в конец */
    __swap(b + pivot_idx * size, b + (nmemb - 1) * size, size);

    char *p = __partition(b, nmemb, size, compar);
    size_t left_size = (p - b) / size;

    qsort(b, left_size, size, compar);
    qsort(p + size, nmemb - left_size - 1, size, compar);
}

/* bsearch - бинарный поиск */
void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *)) {
    const char *b = (const char *)base;
    size_t lo = 0;
    size_t hi = nmemb;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int cmp = compar(key, b + mid * size);

        if (cmp < 0) {
            hi = mid;
        } else if (cmp > 0) {
            lo = mid + 1;
        } else {
            return (void *)(b + mid * size);
        }
    }

    return NULL;
}

/* strdup определен в string.c */
extern char *strdup(const char *s);

char *strndup(const char *s, size_t n) {
    size_t len = 0;
    while (len < n && s[len]) len++;

    char *copy = (char *)malloc(len + 1);
    if (copy) {
        memcpy(copy, s, len);
        copy[len] = '\0';
    }
    return copy;
}

/* Окружение - базовая реализация */
char *getenv(const char *name) {
    (void)name;
    return NULL;
}

int setenv(const char *name, const char *value, int overwrite) {
    (void)name;
    (void)value;
    (void)overwrite;
    return -1;
}

int unsetenv(const char *name) {
    (void)name;
    return -1;
}

/* system - выполнение команды */
void system(const char *command) {
    (void)command;
    /* Заглушка - в реальной реализации нужен fork/exec */
}

/* memalign - выделение по границе */
void *memalign(size_t alignment, size_t size) {
    /* Простая реализация: выделяем блок большего размера */
    size_t total = size + alignment;
    void *ptr = malloc(total);
    if (!ptr) return NULL;

    /* Выравниваем указатель */
    void *aligned = (void *)(((size_t)ptr + alignment - 1) & ~(alignment - 1));

    /* Сохраняем оригинальный указатель перед выровненным */
    ((void **)aligned)[-1] = ptr;

    return aligned;
}

int posix_memalign(void **memptr, size_t alignment, size_t size) {
    void *ptr = memalign(alignment, size);
    if (!ptr) return 1;
    *memptr = ptr;
    return 0;
}
