/*
 * genesisOS — File Manager
 * Файловый менеджер с двойными панелями (Norton Commander стиль)
 * Лицензия: MIT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <fcntl.h>

/* ============================================================
   КОНСТАНТЫ И ТИПЫ
   ============================================================ */

#define MAX_FILES       256
#define MAX_FILENAME    256
#define MAX_PATH        512

/* ANSI цвета */
#define NORMAL_COLOR    "\033[0m"
#define DIR_COLOR       "\033[1;34m"      /* Blue для директорий */
#define EXEC_COLOR      "\033[1;32m"      /* Green для исполняемых */
#define SELECTED_COLOR  "\033[7m"         /* Inverted для выделенных */
#define PANEL_COLOR     "\033[1;33m"      /* Yellow для заголовков панелей */

/* Тип файла */
typedef enum {
    FT_UNKNOWN,
    FT_FILE,
    FT_DIR,
    FT_EXEC,
    FT_LINK
} file_type_t;

/* Элемент файла/директории */
typedef struct {
    char name[MAX_FILENAME];
    char path[MAX_PATH];
    file_type_t type;
    off_t size;
    time_t mtime;
    bool selected;
} file_entry_t;

/* Панель */
typedef struct {
    char path[MAX_PATH];
    file_entry_t files[MAX_FILES];
    int file_count;
    int selected;
    int scroll;
    bool active;
} panel_t;

/* Режим работы */
typedef enum {
    MODE_NORMAL,
    MODE_COPY,
    MODE_MOVE,
    MODE_DELETE,
    MODE_RENAME,
    MODE_VIEW
} operation_mode_t;

/* ============================================================
   ГЛОБАЛЬНОЕ СОСТОЯНИЕ
   ============================================================ */

static panel_t left_panel;
static panel_t right_panel;
static panel_t *active_panel;
static panel_t *inactive_panel;
static operation_mode_t mode = MODE_NORMAL;
static bool running = true;
static int screen_rows, screen_cols;

/* ============================================================
   ANSI УТИЛИТЫ
   ============================================================ */

void ansi_clear(void) {
    printf("\033[2J\033[H");
}

void ansi_move(int row, int col) {
    printf("\033[%d;%dH", row, col);
}

void ansi_reset(void) {
    printf("\033[0m");
}

void ansi_clear_line(void) {
    printf("\033[2K");
}

/* ============================================================
   ФАЙЛОВЫЕ ОПЕРАЦИИ
   ============================================================ */

file_type_t get_file_type(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return FT_UNKNOWN;

    if (S_ISLNK(st.st_mode)) return FT_LINK;
    if (S_ISDIR(st.st_mode)) return FT_DIR;
    if (st.st_mode & S_IXUSR) return FT_EXEC;
    return FT_FILE;
}

void load_directory(panel_t *panel) {
    DIR *dir = opendir(panel->path);
    if (!dir) {
        panel->file_count = 0;
        return;
    }

    panel->file_count = 0;

    /* Добавляем . и .. */
    strcpy(panel->files[panel->file_count].name, ".");
    snprintf(panel->files[panel->file_count].path, MAX_PATH, "%s/.", panel->path);
    panel->files[panel->file_count].type = FT_DIR;
    panel->files[panel->file_count].size = 0;
    panel->files[panel->file_count].selected = false;
    panel->file_count++;

    strcpy(panel->files[panel->file_count].name, "..");
    snprintf(panel->files[panel->file_count].path, MAX_PATH, "%s/..", panel->path);
    panel->files[panel->file_count].type = FT_DIR;
    panel->files[panel->file_count].size = 0;
    panel->files[panel->file_count].selected = false;
    panel->file_count++;

    struct dirent *entry;
    while ((entry = readdir(dir)) && panel->file_count < MAX_FILES) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        snprintf(panel->files[panel->file_count].name, MAX_FILENAME, "%s", entry->d_name);
        snprintf(panel->files[panel->file_count].path, MAX_PATH, "%s/%s",
                 panel->path, entry->d_name);

        struct stat st;
        if (stat(panel->files[panel->file_count].path, &st) == 0) {
            panel->files[panel->file_count].size = st.st_size;
            panel->files[panel->file_count].mtime = st.st_mtime;
        } else {
            panel->files[panel->file_count].size = 0;
            panel->files[panel->file_count].mtime = 0;
        }

        panel->files[panel->file_count].type = get_file_type(panel->files[panel->file_count].path);
        panel->files[panel->file_count].selected = false;
        panel->file_count++;
    }

    closedir(dir);

    /* Сортируем: директории first, затем по имени */
    for (int i = 2; i < panel->file_count; i++) {
        for (int j = i + 1; j < panel->file_count; j++) {
            file_entry_t *a = &panel->files[i];
            file_entry_t *b = &panel->files[j];

            bool a_is_dir = (a->type == FT_DIR);
            bool b_is_dir = (b->type == FT_DIR);

            if (a_is_dir != b_is_dir) {
                if (!a_is_dir) {
                    file_entry_t tmp = *a;
                    *a = *b;
                    *b = tmp;
                }
            } else {
                if (strcmp(a->name, b->name) > 0) {
                    file_entry_t tmp = *a;
                    *a = *b;
                    *b = tmp;
                }
            }
        }
    }

    if (panel->selected >= panel->file_count) {
        panel->selected = panel->file_count - 1;
    }
    if (panel->selected < 0) panel->selected = 0;
}

/* ============================================================
   ОПЕРАЦИИ С ФАЙЛАМИ
   ============================================================ */

int copy_file(const char *src, const char *dst) {
    int fd_src = open(src, O_RDONLY);
    if (fd_src < 0) return -1;

    struct stat st;
    fstat(fd_src, &st);

    int fd_dst = open(dst, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode);
    if (fd_dst < 0) {
        close(fd_src);
        return -1;
    }

    char buffer[8192];
    ssize_t n;

    while ((n = read(fd_src, buffer, sizeof(buffer))) > 0) {
        write(fd_dst, buffer, n);
    }

    close(fd_src);
    close(fd_dst);

    return 0;
}

int copy_directory(const char *src, const char *dst) {
    mkdir(dst, 0755);

    DIR *dir = opendir(src);
    if (!dir) return -1;

    struct dirent *entry;
    char src_path[MAX_PATH];
    char dst_path[MAX_PATH];

    while ((entry = readdir(dir))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        snprintf(src_path, MAX_PATH, "%s/%s", src, entry->d_name);
        snprintf(dst_path, MAX_PATH, "%s/%s", dst, entry->d_name);

        if (get_file_type(src_path) == FT_DIR) {
            copy_directory(src_path, dst_path);
        } else {
            copy_file(src_path, dst_path);
        }
    }

    closedir(dir);
    return 0;
}

int delete_file(const char *path) {
    file_type_t type = get_file_type(path);

    if (type == FT_DIR) {
        /* Удаляем директорию рекурсивно */
        DIR *dir = opendir(path);
        if (!dir) return -1;

        struct dirent *entry;
        char subpath[MAX_PATH];

        while ((entry = readdir(dir))) {
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            snprintf(subpath, MAX_PATH, "%s/%s", path, entry->d_name);
            delete_file(subpath);
        }

        closedir(dir);
        rmdir(path);
    } else {
        unlink(path);
    }

    return 0;
}

int move_file(const char *src, const char *dst) {
    /* Пробуем переименовать (быстро) */
    if (rename(src, dst) == 0) return 0;

    /* Не получилось - копируем и удаляем */
    file_type_t type = get_file_type(src);
    if (type == FT_DIR) {
        copy_directory(src, dst);
    } else {
        copy_file(src, dst);
    }

    delete_file(src);
    return 0;
}

/* ============================================================
   ОТОБРАЖЕНИЕ
   ============================================================ */

void render_panel(panel_t *panel, int x, int width) {
    int panel_height = screen_rows - 3;

    /* Заголовок панели */
    ansi_move(1, x);
    printf(PANEL_COLOR);
    ansi_clear_line();

    /* Показываем путь (обрезаем если длинный) */
    char display_path[MAX_PATH];
    int path_len = strlen(panel->path);
    if (path_len > width - 4) {
        int start = path_len - (width - 7);
        snprintf(display_path, width - 3, "...%s", panel->path + start);
    } else {
        snprintf(display_path, width - 3, "%s", panel->path);
    }

    printf(" %s ", display_path);
    ansi_reset();

    /* Список файлов */
    int visible_count = panel_height - 2;
    int start = panel->scroll;
    int end = start + visible_count;
    if (end > panel->file_count) end = panel->file_count;

    for (int i = start; i < end; i++) {
        ansi_move(i - start + 2, x);
        ansi_clear_line();

        file_entry_t *file = &panel->files[i];

        /* Выделение */
        if (i == panel->selected && panel->active) {
            printf(SELECTED_COLOR);
        }

        /* Тип файла */
        switch (file->type) {
            case FT_DIR:
                printf(DIR_COLOR);
                break;
            case FT_EXEC:
                printf(EXEC_COLOR);
                break;
            default:
                printf(NORMAL_COLOR);
                break;
        }

        /* Имя файла */
        printf(" %-40s", file->name);

        /* Размер (только для файлов) */
        if (file->type == FT_FILE) {
            printf(" %10ld ", (long)file->size);
        }

        ansi_reset();
    }

    /* Индикатор активности */
    ansi_move(panel_height + 1, x);
    ansi_clear_line();
    if (panel->active) {
        printf(PANEL_COLOR " < " NORMAL_COLOR);
    }
}

void render(void) {
    ansi_clear();

    int panel_width = screen_cols / 2 - 1;

    /* Рендерим панели */
    render_panel(&left_panel, 1, panel_width);
    render_panel(&right_panel, panel_width + 2, panel_width);

    /* Нижняя панель - командная строка */
    ansi_move(screen_rows - 2, 1);
    ansi_clear_line();
    printf(PANEL_COLOR "--- Commands ---" NORMAL_COLOR);
    printf("  F3: View  F4: Edit  F5: Copy  F6: Move  F7: Mkdir  F8: Delete  F10: Quit");

    /* Статусная строка */
    ansi_move(screen_rows - 1, 1);
    ansi_clear_line();

    switch (mode) {
        case MODE_NORMAL:
            printf("Normal mode");
            break;
        case MODE_COPY:
            printf(COPY_COLOR "Copy mode - выберите файлы и нажмите Enter" NORMAL_COLOR);
            break;
        case MODE_MOVE:
            printf("Move mode");
            break;
        case MODE_DELETE:
            printf("Delete mode");
            break;
        case MODE_VIEW:
            printf("View mode");
            break;
    }

    ansi_reset();
}

/* ============================================================
   ОБРАБОТКА НАВИГАЦИИ
   ============================================================ */

void enter_directory(panel_t *panel) {
    if (panel->selected < 0 || panel->selected >= panel->file_count) return;

    file_entry_t *file = &panel->files[panel->selected];

    if (file->type == FT_DIR) {
        if (strcmp(file->name, ".") == 0) {
            /* Обновить текущую директорию */
            load_directory(panel);
        } else if (strcmp(file->name, "..") == 0) {
            /* Родительская директория */
            char *last_slash = strrchr(panel->path, '/');
            if (last_slash && last_slash != panel->path) {
                *last_slash = '\0';
            } else {
                strcpy(panel->path, "/");
            }
            load_directory(panel);
        } else {
            /* Вход в поддиректорию */
            if (strcmp(panel->path, "/") == 0) {
                snprintf(panel->path, MAX_PATH, "/%s", file->name);
            } else {
                snprintf(panel->path, MAX_PATH, "%s/%s", panel->path, file->name);
            }
            load_directory(panel);
        }
    }
}

void select_file(panel_t *panel) {
    if (panel->selected < 0 || panel->selected >= panel->file_count) return;

    file_entry_t *file = &panel->files[panel->selected];
    file->selected = !file->selected;
}

void move_selection(panel_t *panel, int delta) {
    panel->selected += delta;

    if (panel->selected < 0) panel->selected = 0;
    if (panel->selected >= panel->file_count) panel->selected = panel->file_count - 1;

    /* Скролл */
    if (panel->selected < panel->scroll) {
        panel->scroll = panel->selected;
    }
    if (panel->selected >= panel->scroll + screen_rows - 5) {
        panel->scroll = panel->selected - screen_rows + 6;
    }
}

void switch_panel(void) {
    active_panel->active = false;
    inactive_panel->active = true;

    panel_t *tmp = active_panel;
    active_panel = inactive_panel;
    inactive_panel = tmp;
}

/* ============================================================
   ОПЕРАЦИИ
   ============================================================ */

void operation_copy(void) {
    /* Копируем выбранные файлы */
    for (int i = 0; i < active_panel->file_count; i++) {
        if (!active_panel->files[i].selected) continue;
        if (active_panel->files[i].type == FT_DIR) continue;  /* Пока только файлы */

        char src[MAX_PATH];
        char dst[MAX_PATH];

        snprintf(src, MAX_PATH, "%s/%s", active_panel->path, active_panel->files[i].name);
        snprintf(dst, MAX_PATH, "%s/%s", inactive_panel->path, active_panel->files[i].name);

        if (copy_file(src, dst) == 0) {
            printf("Скопировано: %s\n", active_panel->files[i].name);
        } else {
            printf("Ошибка копирования: %s\n", active_panel->files[i].name);
        }
    }

    /* Обновляем панель назначения */
    load_directory(inactive_panel);
}

void operation_move(void) {
    for (int i = 0; i < active_panel->file_count; i++) {
        if (!active_panel->files[i].selected) continue;

        char src[MAX_PATH];
        char dst[MAX_PATH];

        snprintf(src, MAX_PATH, "%s/%s", active_panel->path, active_panel->files[i].name);
        snprintf(dst, MAX_PATH, "%s/%s", inactive_panel->path, active_panel->files[i].name);

        if (move_file(src, dst) == 0) {
            printf("Перемещено: %s\n", active_panel->files[i].name);
        } else {
            printf("Ошибка перемещения: %s\n", active_panel->files[i].name);
        }
    }

    load_directory(active_panel);
    load_directory(inactive_panel);
}

void operation_delete(void) {
    for (int i = 0; i < active_panel->file_count; i++) {
        if (!active_panel->files[i].selected) continue;

        char path[MAX_PATH];
        snprintf(path, MAX_PATH, "%s/%s", active_panel->path, active_panel->files[i].name);

        if (delete_file(path) == 0) {
            printf("Удалено: %s\n", active_panel->files[i].name);
        } else {
            printf("Ошибка удаления: %s\n", active_panel->files[i].name);
        }
    }

    load_directory(active_panel);
}

void operation_mkdir(void) {
    printf("\nВведите имя директории: ");
    char name[MAX_FILENAME];
    if (fgets(name, sizeof(name), stdin)) {
        name[strcspn(name, "\n")] = 0;

        char path[MAX_PATH];
        snprintf(path, MAX_PATH, "%s/%s", active_panel->path, name);

        if (mkdir(path, 0755) == 0) {
            printf("Создано: %s\n", name);
            load_directory(active_panel);
        } else {
            printf("Ошибка создания директории\n");
        }
    }
}

void operation_view(void) {
    if (active_panel->selected < 0 || active_panel->selected >= active_panel->file_count) return;

    file_entry_t *file = &active_panel->files[active_panel->selected];
    if (file->type != FT_FILE) return;

    ansi_clear();
    printf(PANEL_COLOR "Просмотр: %s" NORMAL_COLOR "\n\n", file->name);

    char cmd[MAX_PATH * 2];
    snprintf(cmd, sizeof(cmd), "cat \"%s/%s\"", active_panel->path, file->name);
    system(cmd);

    printf("\nНажмите Enter для возврата...");
    getchar();

    render();
}

/* ============================================================
   MAIN
   ============================================================ */

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    /* Инициализация панелей */
    strcpy(left_panel.path, ".");
    strcpy(right_panel.path, "..");

    active_panel = &left_panel;
    inactive_panel = &right_panel;
    left_panel.active = true;
    right_panel.active = false;

    /* Загружаем директории */
    load_directory(&left_panel);
    load_directory(&right_panel);

    /* Определяем размер экрана (упрощённо) */
    screen_rows = 24;
    screen_cols = 80;

    /* Приветствие */
    ansi_clear();
    printf(NORMAL_COLOR "genesisOS File Manager\n");
    printf("Norton Commander style\n\n");
    printf("Клавиши: Enter - войти, Space - выбрать, Tab - переключить панель\n");
    printf("F5 - копировать, F6 - переместить, F7 - создать директорию, F8 - удалить\n");
    printf("Нажмите любую клавишу для продолжения...\n");

    getchar();

    render();

    /* Основной цикл */
    while (running) {
        int c = getchar();

        switch (c) {
            /* Навигация */
            case 'j':
            case '\033': {
                getchar(); /* [ */
                c = getchar();
                if (c == 'B') {  /* Стрелка вниз */
                    move_selection(active_panel, 1);
                }
                break;
            }
            case 'k': {
                getchar(); /* [ */
                c = getchar();
                if (c == 'A') {  /* Стрелка вверх */
                    move_selection(active_panel, -1);
                }
                break;
            }
            case '\t':
                switch_panel();
                break;

            case '\n':
            case '\r':
                enter_directory(active_panel);
                break;

            case ' ':
                select_file(active_panel);
                move_selection(active_panel, 1);
                break;

            /* Функциональные клавиши */
            case 'F':
            case 'f': {
                c = getchar();
                if (c == '3') {  /* F3 - View */
                    operation_view();
                } else if (c == '5') {  /* F5 - Copy */
                    operation_copy();
                } else if (c == '6') {  /* F6 - Move */
                    operation_move();
                } else if (c == '7') {  /* F7 - Mkdir */
                    operation_mkdir();
                } else if (c == '8') {  /* F8 - Delete */
                    operation_delete();
                }
                break;
            }

            /* Выход */
            case 'q':
            case 'Q':
                running = false;
                break;

            /* Домашняя директория */
            case '~':
                strcpy(active_panel->path, getenv("HOME") ? getenv("HOME") : ".");
                load_directory(active_panel);
                break;

            /* Обновить */
            case 'r':
            case 'R':
                load_directory(&left_panel);
                load_directory(&right_panel);
                break;

            default:
                break;
        }

        render();
    }

    ansi_clear();
    printf("До свидания!\n");

    return 0;
}
