/*
 * genesisOS — Text Editor (vi-like)
 * Текстовый редактор с режимами: normal, insert, command
 * Лицензия: MIT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

/* ============================================================
   КОНСТАНТЫ И ТИПЫ
   ============================================================ */

#define MAX_LINES     10000
#define MAX_LINE_LEN  1024
#define MAX_FILENAME  256

/* Режимы редактора */
typedef enum {
    MODE_NORMAL,     /* Обычный режим - команды навигации */
    MODE_INSERT,     /* Режим вставки - ввод текста */
    MODE_COMMAND     /* Командный режим - :команды */
} edit_mode_t;

/* Состояние редактора */
typedef struct {
    char *lines[MAX_LINES];
    int line_count;
    int cursor_row;
    int cursor_col;
    int scroll_row;
    char filename[MAX_FILENAME];
    edit_mode_t mode;
    bool modified;
    char command_buf[256];
    int command_pos;
    int screen_rows;
    int screen_cols;
    char *clipboard;
} editor_state_t;

/* ANSI цвета */
#define NORMAL_COLOR   "\033[0m"
#define COMMAND_COLOR  "\033[1;32m"
#define INSERT_COLOR   "\033[1;33m"
#define STATUS_COLOR   "\033[1;34m"
#define ERROR_COLOR    "\033[1;31m"

/* ============================================================
   ГЛОБАЛЬНЫЕ ПЕРЕМЕННЫЕ
   ============================================================ */

static editor_state_t ed;
static bool running = true;

/* ============================================================
   ANSI УТИЛИТЫ
   ============================================================ */

void ansi_clear(void) {
    printf("\033[2J\033[H");
}

void ansi_move(int row, int col) {
    printf("\033[%d;%dH", row, col);
}

void ansi_save(void) {
    printf("\033[s");
}

void ansi_restore(void) {
    printf("\033[u");
}

void ansi_reset(void) {
    printf("\033[0m");
}

void ansi_clear_line(void) {
    printf("\033[2K");
}

/* ============================================================
   УПРАВЛЕНИЕ СТРОКАМИ
   ============================================================ */

void editor_init(void) {
    ed.line_count = 1;
    ed.lines[0] = malloc(1);
    ed.lines[0][0] = '\0';
    ed.cursor_row = 0;
    ed.cursor_col = 0;
    ed.scroll_row = 0;
    ed.filename[0] = '\0';
    ed.mode = MODE_NORMAL;
    ed.modified = false;
    ed.command_buf[0] = '\0';
    ed.command_pos = 0;
    ed.screen_rows = 24;
    ed.screen_cols = 80;
    ed.clipboard = NULL;
}

void editor_free(void) {
    for (int i = 0; i < ed.line_count; i++) {
        free(ed.lines[i]);
    }
    if (ed.clipboard) free(ed.clipboard);
}

/* Вставить строку */
void insert_line(int pos, const char *text) {
    if (ed.line_count >= MAX_LINES) return;

    for (int i = ed.line_count; i > pos; i--) {
        ed.lines[i] = ed.lines[i - 1];
    }

    ed.lines[pos] = malloc(strlen(text) + 1);
    strcpy(ed.lines[pos], text);
    ed.line_count++;
    ed.modified = true;
}

/* Удалить строку */
void delete_line(int pos) {
    if (pos < 0 || pos >= ed.line_count) return;
    if (ed.line_count <= 1) return;

    free(ed.lines[pos]);

    for (int i = pos; i < ed.line_count - 1; i++) {
        ed.lines[i] = ed.lines[i + 1];
    }

    ed.line_count--;
    if (ed.cursor_row >= ed.line_count) {
        ed.cursor_row = ed.line_count - 1;
    }
    ed.modified = true;
}

/* Вставить символ в строку */
void insert_char(int row, int col, char c) {
    if (row < 0 || row >= ed.line_count) return;

    int len = strlen(ed.lines[row]);
    if (col > len) col = len;

    ed.lines[row] = realloc(ed.lines[row], len + 2);
    memmove(ed.lines[row] + col + 1, ed.lines[row] + col, len - col + 1);
    ed.lines[row][col] = c;
    ed.cursor_col++;
    ed.modified = true;
}

/* Удалить символ */
void delete_char(int row, int col) {
    if (row < 0 || row >= ed.line_count) return;

    int len = strlen(ed.lines[row]);
    if (col <= 0 || col > len) return;

    memmove(ed.lines[row] + col - 1, ed.lines[row] + col, len - col + 1);
    ed.lines[row] = realloc(ed.lines[row], len);
    ed.cursor_col--;
    ed.modified = true;
}

/* Разбить строку */
void split_line(int row, int col) {
    if (row < 0 || row >= ed.line_count) return;

    int len = strlen(ed.lines[row]);
    if (col > len) col = len;

    char *rest = malloc(len - col + 1);
    strcpy(rest, ed.lines[row] + col);

    ed.lines[row][col] = '\0';
    ed.lines[row] = realloc(ed.lines[row], col + 1);

    insert_line(row + 1, rest);
    free(rest);

    ed.cursor_row = row + 1;
    ed.cursor_col = 0;
}

/* Объединить строки */
void join_lines(int row) {
    if (row < 0 || row >= ed.line_count - 1) return;

    int len1 = strlen(ed.lines[row]);
    int len2 = strlen(ed.lines[row + 1]);

    ed.lines[row] = realloc(ed.lines[row], len1 + len2 + 1);
    strcat(ed.lines[row], ed.lines[row + 1]);

    delete_line(row + 1);
}

/* ============================================================
   НАВИГАЦИЯ
   ============================================================ */

void move_cursor(int row, int col) {
    if (row < 0) row = 0;
    if (row >= ed.line_count) row = ed.line_count - 1;

    int line_len = strlen(ed.lines[row]);
    if (col < 0) col = 0;
    if (col > line_len) col = line_len;

    ed.cursor_row = row;
    ed.cursor_col = col;

    /* Скролл */
    if (ed.cursor_row < ed.scroll_row) {
        ed.scroll_row = ed.cursor_row;
    }
    if (ed.cursor_row >= ed.scroll_row + ed.screen_rows - 2) {
        ed.scroll_row = ed.cursor_row - ed.screen_rows + 3;
    }
}

void move_word_forward(void) {
    int row = ed.cursor_row;
    int col = ed.cursor_col;
    int len = strlen(ed.lines[row]);

    /* Пропускаем текущее слово */
    while (col < len && ed.lines[row][col] == ' ') col++;
    while (col < len && ed.lines[row][col] != ' ') col++;

    /* Пропускаем пробелы */
    while (col < len && ed.lines[row][col] == ' ') col++;

    if (col >= len && row < ed.line_count - 1) {
        move_cursor(row + 1, 0);
    } else {
        move_cursor(row, col);
    }
}

void move_word_backward(void) {
    int row = ed.cursor_row;
    int col = ed.cursor_col;

    if (col == 0 && row > 0) {
        row--;
        col = strlen(ed.lines[row]);
    }

    /* Пропускаем пробелы назад */
    while (col > 0 && ed.lines[row][col - 1] == ' ') col--;

    /* Пропускаем слово назад */
    while (col > 0 && ed.lines[row][col - 1] != ' ') col--;

    move_cursor(row, col);
}

void goto_line(int line) {
    if (line < 1) line = 1;
    if (line > ed.line_count) line = ed.line_count;
    move_cursor(line - 1, 0);
}

void page_up(void) {
    int new_row = ed.cursor_row - (ed.screen_rows - 2);
    if (new_row < 0) new_row = 0;
    move_cursor(new_row, 0);
}

void page_down(void) {
    int new_row = ed.cursor_row + (ed.screen_rows - 2);
    if (new_row >= ed.line_count) new_row = ed.line_count - 1;
    move_cursor(new_row, 0);
}

void goto_beginning(void) {
    move_cursor(0, 0);
}

void goto_end(void) {
    move_cursor(ed.line_count - 1, strlen(ed.lines[ed.line_count - 1]));
}

/* ============================================================
   ПОИСК
   ============================================================ */

int search(const char *pattern, int start_row) {
    int len = strlen(pattern);
    if (len == 0) return -1;

    for (int i = start_row; i < ed.line_count; i++) {
        char *found = strstr(ed.lines[i], pattern);
        if (found) {
            return i;
        }
    }

    /* Ищем с начала */
    for (int i = 0; i < start_row; i++) {
        char *found = strstr(ed.lines[i], pattern);
        if (found) {
            return i;
        }
    }

    return -1;
}

/* ============================================================
   ВЫРЕЗАНИЕ/ВСТАВКА
   ============================================================ */

void delete_line_to_clipboard(int row) {
    if (row < 0 || row >= ed.line_count) return;

    if (ed.clipboard) free(ed.clipboard);
    ed.clipboard = malloc(strlen(ed.lines[row]) + 1);
    strcpy(ed.clipboard, ed.lines[row]);

    delete_line(row);
    ed.cursor_col = 0;
    ed.modified = true;
}

void yank_line(int row) {
    if (row < 0 || row >= ed.line_count) return;

    if (ed.clipboard) free(ed.clipboard);
    ed.clipboard = malloc(strlen(ed.lines[row]) + 1);
    strcpy(ed.clipboard, ed.lines[row]);
}

void paste(void) {
    if (!ed.clipboard) return;

    /* Вставляем после текущей строки */
    insert_line(ed.cursor_row + 1, ed.clipboard);
    move_cursor(ed.cursor_row + 1, 0);
}

/* ============================================================
   ФАЙЛОВЫЕ ОПЕРАЦИИ
   ============================================================ */

int file_save(void) {
    if (ed.filename[0] == '\0') {
        return -1;  /* Нет имени файла */
    }

    int fd = open(ed.filename, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;

    for (int i = 0; i < ed.line_count; i++) {
        write(fd, ed.lines[i], strlen(ed.lines[i]));
        write(fd, "\n", 1);
    }

    close(fd);
    ed.modified = false;
    return 0;
}

int file_save_as(const char *filename) {
    strncpy(ed.filename, filename, MAX_FILENAME - 1);
    ed.filename[MAX_FILENAME - 1] = '\0';
    return file_save();
}

int file_open(const char *filename) {
    struct stat st;
    if (stat(filename, &st) != 0) return -1;

    FILE *f = fopen(filename, "r");
    if (!f) return -1;

    /* Очищаем буфер */
    for (int i = 0; i < ed.line_count; i++) {
        free(ed.lines[i]);
    }

    ed.line_count = 0;
    char line[MAX_LINE_LEN];

    while (fgets(line, sizeof(line), f) && ed.line_count < MAX_LINES) {
        /* Убираем перевод строки */
        int len = strlen(line);
        if (len > 0 && line[len - 1] == '\n') {
            line[len - 1] = '\0';
        }

        ed.lines[ed.line_count] = malloc(len + 1);
        strcpy(ed.lines[ed.line_count], line);
        ed.line_count++;
    }

    fclose(f);

    strncpy(ed.filename, filename, MAX_FILENAME - 1);
    ed.filename[MAX_FILENAME - 1] = '\0';
    ed.modified = false;
    ed.cursor_row = 0;
    ed.cursor_col = 0;

    return 0;
}

/* ============================================================
   КОМАНДЫ
   ============================================================ */

void editor_command(const char *cmd) {
    if (strlen(cmd) == 0) return;

    if (cmd[0] == 'w' && cmd[1] == 'q') {
        /* Сохранить и выйти */
        if (ed.filename[0] == '\0') {
            printf("\a");  /* Звуковой сигнал - нет имени файла */
            return;
        }
        file_save();
        running = false;

    } else if (cmd[0] == 'w') {
        /* Сохранить */
        if (ed.filename[0] == '\0') {
            printf("\a");
            return;
        }
        if (file_save() != 0) {
            printf(ERROR_COLOR "Ошибка сохранения!" NORMAL_COLOR "\n");
        }

    } else if (cmd[0] == 'q') {
        /* Выход */
        if (ed.modified) {
            printf(ERROR_COLOR "Файл изменён! Используйте :q! для выхода без сохранения" NORMAL_COLOR "\n");
            return;
        }
        running = false;

    } else if (cmd[0] == 'q' && cmd[1] == '!') {
        /* Выход без сохранения */
        running = false;

    } else if (cmd[0] == '!') {
        /* Shell команда */
        system(cmd + 1);

    } else if (cmd[0] >= '1' && cmd[0] <= '9') {
        /* Номер строки */
        int line = atoi(cmd);
        goto_line(line);

    } else if (cmd[0] == '/') {
        /* Поиск */
        int found = search(cmd + 1, ed.cursor_row + 1);
        if (found >= 0) {
            move_cursor(found, 0);
        } else {
            printf(ERROR_COLOR "Не найдено" NORMAL_COLOR "\n");
        }

    } else {
        printf(ERROR_COLOR "Неизвестная команда: %s" NORMAL_COLOR "\n", cmd);
    }
}

/* ============================================================
   ОТОБРАЖЕНИЕ
   ============================================================ */

void render(void) {
    ansi_move(1, 1);

    /* Отображаем строки */
    for (int i = 0; i < ed.screen_rows - 1; i++) {
        int line_num = ed.scroll_row + i;
        if (line_num >= ed.line_count) break;

        ansi_clear_line();

        /* Номер строки */
        printf("%4d ", line_num + 1);

        /* Строка */
        int col = 7;
        int max_col = ed.screen_cols - 7;

        char *line = ed.lines[line_num];
        int len = strlen(line);

        for (int j = 0; j < len && col < max_col; j++) {
            /* Подсветка табуляции */
            if (line[j] == '\t') {
                printf("        ");
                col += 8;
            } else {
                putchar(line[j]);
                col++;
            }
        }

        /* Курсор */
        if (line_num == ed.cursor_row && ed.cursor_col + 7 < ed.screen_cols) {
            ansi_move(i + 1, ed.cursor_col + 7);
            printf("\033[7m \033[0m");
        }

        printf("\n");
    }

    /* Очищаем остаток экрана */
    for (int i = ed.line_count - ed.scroll_row; i < ed.screen_rows - 1; i++) {
        ansi_move(i + 1, 1);
        ansi_clear_line();
    }

    /* Статусная строка */
    ansi_move(ed.screen_rows, 1);
    ansi_clear_line();

    printf(STATUS_COLOR "--");

    switch (ed.mode) {
        case MODE_NORMAL:
            printf(" NORMAL ");
            break;
        case MODE_INSERT:
            printf(INSERT_COLOR "-- INSERT --" NORMAL_COLOR " ");
            break;
        case MODE_COMMAND:
            printf(COMMAND_COLOR ":");
            for (int i = 0; i < ed.command_pos; i++) {
                putchar(ed.command_buf[i]);
            }
            printf(" " NORMAL_COLOR);
            break;
    }

    /* Имя файла */
    if (ed.filename[0]) {
        printf("%s", ed.filename);
        if (ed.modified) {
            printf(" [изменён]");
        }
    } else {
        printf("[Без имени]");
    }

    /* Номер строки */
    printf(" %d/%d", ed.cursor_row + 1, ed.line_count);

    ansi_reset();
    ansi_move(ed.screen_rows - ed.line_count + ed.cursor_row + 1,
              ed.cursor_col + 7);
}

/* ============================================================
   ОБРАБОТКА КЛАВИШ
   ============================================================ */

void handle_normal_key(int c) {
    switch (c) {
        /* Навигация */
        case 'h':
            move_cursor(ed.cursor_row, ed.cursor_col - 1);
            break;
        case 'j':
            move_cursor(ed.cursor_row + 1, ed.cursor_col);
            break;
        case 'k':
            move_cursor(ed.cursor_row - 1, ed.cursor_col);
            break;
        case 'l':
            move_cursor(ed.cursor_row, ed.cursor_col + 1);
            break;
        case 'w':
            move_word_forward();
            break;
        case 'b':
            move_word_backward();
            break;
        case '0':
            move_cursor(ed.cursor_row, 0);
            break;
        case '$':
            move_cursor(ed.cursor_row, strlen(ed.lines[ed.cursor_row]));
            break;
        case 'G':
            goto_end();
            break;
        case 'g':
            getchar(); /* g */
            goto_beginning();
            break;

        /* Страницы */
        case 'f':
            getchar(); /* f и символ */
            page_down();
            break;
        case 'b':
            page_up();
            break;

        /* Редактирование */
        case 'i':
            ed.mode = MODE_INSERT;
            break;
        case 'a':
            ed.mode = MODE_INSERT;
            move_cursor(ed.cursor_row, ed.cursor_col + 1);
            break;
        case 'A':
            ed.mode = MODE_INSERT;
            move_cursor(ed.cursor_row, strlen(ed.lines[ed.cursor_row]));
            break;
        case 'o':
            insert_line(ed.cursor_row + 1, "");
            ed.mode = MODE_INSERT;
            move_cursor(ed.cursor_row + 1, 0);
            break;
        case 'O':
            insert_line(ed.cursor_row, "");
            ed.mode = MODE_INSERT;
            move_cursor(ed.cursor_row, 0);
            break;
        case 'x':
            delete_char(ed.cursor_row, ed.cursor_col + 1);
            break;
        case 'X':
            delete_char(ed.cursor_row, ed.cursor_col);
            break;
        case 'J':
            join_lines(ed.cursor_row);
            break;

        /* Удаление */
        case 'd':
            c = getchar();
            if (c == 'd') {
                delete_line_to_clipboard(ed.cursor_row);
            } else if (c == 'w') {
                /* Удалить слово вперёд */
                int start = ed.cursor_col;
                move_word_forward();
                int end = ed.cursor_col;
                /* TODO: удалить символы */
            }
            break;

        /* Копирование */
        case 'y':
            c = getchar();
            if (c == 'y') {
                yank_line(ed.cursor_row);
            }
            break;

        /* Вставка */
        case 'p':
            paste();
            break;
        case 'P':
            move_cursor(ed.cursor_row, ed.cursor_col);
            paste();
            break;

        /* Отмена */
        case 'u':
            /* TODO: реализовать undo */
            break;

        /* Команды */
        case ':':
            ed.mode = MODE_COMMAND;
            ed.command_buf[0] = '\0';
            ed.command_pos = 0;
            break;

        /* Поиск */
        case '/':
            ed.mode = MODE_COMMAND;
            ed.command_buf[0] = '/';
            ed.command_buf[1] = '\0';
            ed.command_pos = 1;
            break;

        /* Выход */
        case 'Z':
            c = getchar();
            if (c == 'Q') {
                running = false;
            } else if (c == 'Z') {
                if (ed.filename[0] == '\0') {
                    printf("\a");
                } else {
                    file_save();
                    running = false;
                }
            }
            break;

        default:
            break;
    }
}

void handle_insert_key(int c) {
    switch (c) {
        case 27:  /* Escape */
            ed.mode = MODE_NORMAL;
            move_cursor(ed.cursor_row, ed.cursor_col);
            break;

        case 127:  /* Backspace */
        case '\b':
            if (ed.cursor_col > 0) {
                delete_char(ed.cursor_row, ed.cursor_col);
            } else if (ed.cursor_row > 0) {
                /* Объединяем с предыдущей строкой */
                int prev_len = strlen(ed.lines[ed.cursor_row - 1]);
                join_lines(ed.cursor_row - 1);
                ed.cursor_col = prev_len;
            }
            break;

        case '\n':
        case '\r':
            split_line(ed.cursor_row, ed.cursor_col);
            break;

        case '\t':
            /* Табуляция - 8 пробелов */
            for (int i = 0; i < 8; i++) {
                insert_char(ed.cursor_row, ed.cursor_col, ' ');
            }
            break;

        default:
            if (c >= 32 && c < 127) {
                insert_char(ed.cursor_row, ed.cursor_col, c);
            }
            break;
    }
}

void handle_command_key(int c) {
    if (c == 27) {  /* Escape - отмена команды */
        ed.mode = MODE_NORMAL;
        ed.command_buf[0] = '\0';
        ed.command_pos = 0;
        return;
    }

    if (c == '\n' || c == '\r') {
        /* Выполняем команду */
        editor_command(ed.command_buf);
        ed.mode = MODE_NORMAL;
        ed.command_buf[0] = '\0';
        ed.command_pos = 0;
        return;
    }

    if (c == 127 || c == '\b') {
        /* Backspace */
        if (ed.command_pos > 0) {
            ed.command_buf[--ed.command_pos] = '\0';
        }
        return;
    }

    if (ed.command_pos < 255) {
        ed.command_buf[ed.command_pos++] = c;
        ed.command_buf[ed.command_pos] = '\0';
    }
}

/* ============================================================
   MAIN
   ============================================================ */

int main(int argc, char *argv[]) {
    editor_init();

    /* Обрабатываем аргументы */
    if (argc > 1) {
        if (file_open(argv[1]) != 0) {
            printf("Не удалось открыть файл: %s\n", argv[1]);
            return 1;
        }
    }

    /* Приветствие */
    ansi_clear();
    printf(NORMAL_COLOR "genesisOS vi-like Editor\n");
    printf("Команды: i - вставка, :w - сохранить, :q - выход, / - поиск\n");
    printf("Навигация: h,j,k,l или стрелки\n");

    render();

    /* Основной цикл */
    while (running) {
        int c = getchar();

        switch (ed.mode) {
            case MODE_NORMAL:
                handle_normal_key(c);
                break;
            case MODE_INSERT:
                handle_insert_key(c);
                break;
            case MODE_COMMAND:
                handle_command_key(c);
                break;
        }

        render();
    }

    ansi_clear();
    editor_free();

    return 0;
}
