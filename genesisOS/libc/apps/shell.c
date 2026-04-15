/*
 * genesisOS — Shell
 * Командная оболочка с поддержкой ANSI цветов, истории, табуляции и пайпов
 * Лицензия: MIT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <errno.h>

/* ============================================================
   КОНСТАНТЫ И ТИПЫ
   ============================================================ */

#define MAX_INPUT_LEN    256
#define MAX_ARGS         32
#define MAX_HISTORY      32
#define MAX_COMPLETIONS  16

/* ANSI цвета */
#define ANSI_RESET     "\033[0m"
#define ANSI_BOLD      "\033[1m"
#define ANSI_DIM       "\033[2m"
#define ANSI_UNDERLINE "\033[4m"
#define ANSI_BLINK     "\033[5m"

#define ANSI_FG_BLACK   "\033[30m"
#define ANSI_FG_RED     "\033[31m"
#define ANSI_FG_GREEN   "\033[32m"
#define ANSI_FG_YELLOW  "\033[33m"
#define ANSI_FG_BLUE    "\033[34m"
#define ANSI_FG_MAGENTA "\033[35m"
#define ANSI_FG_CYAN    "\033[36m"
#define ANSI_FG_WHITE   "\033[37m"

#define ANSI_BG_BLACK   "\033[40m"
#define ANSI_BG_RED     "\033[41m"
#define ANSI_BG_GREEN   "\033[42m"
#define ANSI_BG_YELLOW  "\033[43m"
#define ANSI_BG_BLUE    "\033[44m"
#define ANSI_BG_MAGENTA "\033[45m"
#define ANSI_BG_CYAN    "\033[46m"
#define ANSI_BG_WHITE   "\033[47m"

/* ============================================================
   ГЛОБАЛЬНЫЕ ПЕРЕМЕННЫЕ
   ============================================================ */

static char *history[MAX_HISTORY];
static int history_count = 0;
static int history_pos = -1;

/* ============================================================
   ANSI ВЫВОД
   ============================================================ */

void ansi_set_color(const char *color) {
    printf("%s", color);
}

void ansi_reset(void) {
    printf("%s", ANSI_RESET);
}

void ansi_clear_screen(void) {
    printf("\033[2J\033[H");
}

void ansi_clear_line(void) {
    printf("\033[2K");
}

void ansi_move_cursor(int row, int col) {
    printf("\033[%d;%dH", row, col);
}

void ansi_save_cursor(void) {
    printf("\033[s");
}

void ansi_restore_cursor(void) {
    printf("\033[u");
}

/* ============================================================
   ИСТОРИЯ КОМАНД
   ============================================================ */

void history_add(const char *cmd) {
    if (!cmd || strlen(cmd) == 0) return;
    if (history_count > 0 && strcmp(history[history_count - 1], cmd) == 0) return;

    if (history_count < MAX_HISTORY) {
        history[history_count++] = strdup(cmd);
    } else {
        free(history[0]);
        for (int i = 0; i < MAX_HISTORY - 1; i++) {
            history[i] = history[i + 1];
        }
        history[MAX_HISTORY - 1] = strdup(cmd);
    }
    history_pos = history_count;
}

const char* history_get_prev(void) {
    if (history_count == 0) return "";
    if (history_pos > 0) {
        history_pos--;
    }
    return history[history_pos];
}

const char* history_get_next(void) {
    if (history_count == 0) return "";
    if (history_pos < history_count - 1) {
        history_pos++;
    }
    return history[history_pos];
}

void history_reset_pos(void) {
    history_pos = history_count;
}

/* ============================================================
   ТАБУЛЯЦИЯ (АВТОДОПОЛНЕНИЕ)
   ============================================================ */

typedef struct {
    char *files[MAX_COMPLETIONS];
    int count;
} completion_t;

void completion_init(completion_t *c) {
    c->count = 0;
    for (int i = 0; i < MAX_COMPLETIONS; i++) {
        c->files[i] = NULL;
    }
}

void completion_add(completion_t *c, const char *s) {
    if (c->count >= MAX_COMPLETIONS) return;
    c->files[c->count++] = strdup(s);
}

/* Простая реализация: дополняем по известным командам */
void complete_command(const char *prefix, completion_t *c) {
    const char *commands[] = {
        "ls", "cd", "pwd", "cat", "echo", "rm", "cp", "mv", "mkdir",
        "rmdir", "touch", "chmod", "chown", "grep", "find", "ps",
        "kill", "top", "df", "du", "free", "uname", "hostname",
        "clear", "exit", "help", "date", "cal", "whoami", "id",
        "ping", "curl", "wget", "tar", "gzip", "gunzip", "make",
        "gcc", "vim", "nano", "less", "more", "head", "tail",
        "sort", "uniq", "wc", "cut", "awk", "sed", "diff"
    };

    int prefix_len = strlen(prefix);
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        if (prefix_len == 0 || strncmp(commands[i], prefix, prefix_len) == 0) {
            completion_add(c, commands[i]);
        }
    }
}

void complete_path(const char *prefix, completion_t *c) {
    /* Упрощённая реализация - только для демонстрации */
    /* В реальной системе нужно использовать opendir/readdir */
    (void)prefix;
    (void)c;
}

int complete(char *input, int cursor_pos) {
    /* Находим начало слова для дополнения */
    int start = cursor_pos;
    while (start > 0 && input[start - 1] != ' ' && input[start - 1] != '/') {
        start--;
    }

    char prefix[64] = {0};
    int prefix_len = cursor_pos - start;
    if (prefix_len > 0 && prefix_len < 64) {
        strncpy(prefix, input + start, prefix_len);
    }

    completion_t comp;
    completion_init(&comp);

    /* Определяем, что дополняем - команду или путь */
    if (start == 0 || (start > 0 && input[start - 1] == ' ')) {
        complete_command(prefix, &comp);
    } else {
        complete_path(prefix, &comp);
    }

    if (comp.count == 0) {
        return 0;
    }

    if (comp.count == 1) {
        /* Одно дополнение - вставляем */
        int comp_len = strlen(comp.files[0]);
        int input_len = strlen(input);

        /* Сдвигаем строку */
        for (int i = input_len; i >= cursor_pos; i--) {
            input[i + comp_len - prefix_len] = input[i];
        }

        /* Вставляем дополнение */
        strncpy(input + start, comp.files[0], comp_len);
        printf("\r%s$ %s", ANSI_FG_GREEN, ANSI_RESET);
        printf("%s", input);
        printf("\r%s$ %s", ANSI_FG_GREEN, ANSI_RESET);

        /* Возвращаем курсор на место */
        int new_pos = start + comp_len;
        for (int i = strlen(input); i >= new_pos; i--) {
            printf("\b");
        }

    } else {
        /* Несколько дополнений - показываем список */
        printf("\r\n");
        for (int i = 0; i < comp.count; i++) {
            printf("  %s\n", comp.files[i]);
        }
        printf("%s$ %s%s", ANSI_FG_GREEN, ANSI_RESET, input);
    }

    /* Освобождаем память */
    for (int i = 0; i < comp.count; i++) {
        free(comp.files[i]);
    }

    return comp.count;
}

/* ============================================================
   ПАРСИНГ КОМАНДНОЙ СТРОКИ
   ============================================================ */

typedef struct {
    char *args[MAX_ARGS];
    int argc;
    char *input_file;    /* < file */
    char *output_file;   /* > file */
    bool append;         /* >> file */
    bool background;     /* & */
} command_t;

void command_init(command_t *cmd) {
    cmd->argc = 0;
    cmd->input_file = NULL;
    cmd->output_file = NULL;
    cmd->append = false;
    cmd->background = false;

    for (int i = 0; i < MAX_ARGS; i++) {
        cmd->args[i] = NULL;
    }
}

void command_free(command_t *cmd) {
    for (int i = 0; i < cmd->argc; i++) {
        free(cmd->args[i]);
        cmd->args[i] = NULL;
    }
    if (cmd->input_file) free(cmd->input_file);
    if (cmd->output_file) free(cmd->output_file);
    command_init(cmd);
}

/* Разбиение строки по пайпам */
int parse_pipes(const char *input, char **commands) {
    int count = 0;
    const char *start = input;
    const char *p = input;

    while (*p && count < MAX_ARGS - 1) {
        if (*p == '|') {
            int len = p - start;
            commands[count] = malloc(len + 1);
            strncpy(commands[count], start, len);
            commands[count][len] = '\0';
            count++;
            start = p + 1;
        }
        p++;
    }

    /* Последняя команда */
    int len = p - start;
    commands[count] = malloc(len + 1);
    strncpy(commands[count], start, len);
    commands[count][len] = '\0';
    count++;

    commands[count] = NULL;
    return count;
}

/* Парсинг одной команды */
int parse_command(const char *input, command_t *cmd) {
    command_init(cmd);

    char buf[MAX_INPUT_LEN];
    strncpy(buf, input, MAX_INPUT_LEN - 1);
    buf[MAX_INPUT_LEN - 1] = '\0';

    /* Убираем завершающие пробелы и переводы строк */
    int len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ')) {
        buf[--len] = '\0';
    }

    if (len == 0) return 0;

    /* Проверяем фоновый режим */
    if (len > 0 && buf[len - 1] == '&') {
        cmd->background = true;
        buf[--len] = '\0';
    }

    /* Парсим перенаправления */
    char *in_redirect = strchr(buf, '<');
    char *out_redirect = strchr(buf, '>');

    if (in_redirect) {
        *in_redirect = '\0';
        in_redirect++;
        while (*in_redirect == ' ') in_redirect++;
        char *end = in_redirect;
        while (*end && *end != ' ') end--;
        *end = '\0';
        cmd->input_file = strdup(in_redirect);
    }

    if (out_redirect) {
        if (out_redirect[1] == '>') {
            cmd->append = true;
            out_redirect++;
        }
        *out_redirect = '\0';
        out_redirect++;
        while (*out_redirect == ' ') out_redirect++;
        char *end = out_redirect;
        while (*end && *end != ' ') end--;
        *end = '\0';
        cmd->output_file = strdup(out_redirect);
    }

    /* Разбиваем на аргументы */
    char *token = strtok(buf, " ");
    while (token && cmd->argc < MAX_ARGS - 1) {
        cmd->args[cmd->argc++] = strdup(token);
        token = strtok(NULL, " ");
    }

    return cmd->argc;
}

/* ============================================================
   ВСТРОЕННЫЕ КОМАНДЫ
   ============================================================ */

int builtin_cd(const char *path) {
    if (!path || strlen(path) == 0) {
        /* Переход в домашнюю директорию */
        path = getenv("HOME");
        if (!path) path = "/";
    }

    if (chdir(path) != 0) {
        printf("cd: %s: %s\n", path, strerror(errno));
        return 1;
    }
    return 0;
}

int builtin_pwd(void) {
    char cwd[256];
    if (getcwd(cwd, sizeof(cwd))) {
        printf("%s\n", cwd);
    } else {
        printf("pwd: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}

int builtin_echo(int argc, char *argv[]) {
    for (int i = 1; i < argc; i++) {
        if (i > 1) printf(" ");
        printf("%s", argv[i]);
    }
    printf("\n");
    return 0;
}

int builtin_exit(const char *arg) {
    int status = 0;
    if (arg) {
        status = atoi(arg);
    }
    exit(status);
    return 0;
}

int builtin_history(void) {
    for (int i = 0; i < history_count; i++) {
        printf("  %d  %s\n", i + 1, history[i]);
    }
    return 0;
}

int builtin_help(void) {
    printf(ANSI_FG_CYAN "genesisOS Shell" ANSI_RESET "\n");
    printf(ANSI_FG_YELLOW "Встроенные команды:" ANSI_RESET "\n");
    printf("  cd <dir>      - сменить директорию\n");
    printf("  pwd           - показать текущую директорию\n");
    printf("  echo <args>   - вывести аргументы\n");
    printf("  exit [code]   - выйти из шелла\n");
    printf("  history       - показать историю команд\n");
    printf("\n" ANSI_FG_YELLOW "Особенности:" ANSI_RESET "\n");
    printf("  Tab           - автодополнение\n");
    printf("  Стрелки       - история команд\n");
    printf("  |             - пайпы\n");
    printf("  > / <         - перенаправление ввода/вывода\n");
    printf("  &             - фоновое выполнение\n");
    return 0;
}

int run_builtin(command_t *cmd) {
    if (cmd->argc == 0) return -1;

    if (strcmp(cmd->args[0], "cd") == 0) {
        return builtin_cd(cmd->args[1]);
    }
    if (strcmp(cmd->args[0], "pwd") == 0) {
        return builtin_pwd();
    }
    if (strcmp(cmd->args[0], "echo") == 0) {
        return builtin_echo(cmd->argc, cmd->args);
    }
    if (strcmp(cmd->args[0], "exit") == 0) {
        return builtin_exit(cmd->args[1]);
    }
    if (strcmp(cmd->args[0], "history") == 0) {
        return builtin_history();
    }
    if (strcmp(cmd->args[0], "help") == 0) {
        return builtin_help();
    }

    return -1;
}

/* ============================================================
   ВЫПОЛНЕНИЕ КОМАНД
   ============================================================ */

int execute_command(command_t *cmd) {
    /* Проверяем встроенные команды */
    int builtin_result = run_builtin(cmd);
    if (builtin_result >= 0) {
        return builtin_result;
    }

    /* Создаём дочерний процесс */
    pid_t pid = fork();

    if (pid < 0) {
        printf("fork: %s\n", strerror(errno));
        return 1;
    }

    if (pid == 0) {
        /* Дочерний процесс */

        /* Перенаправление ввода */
        if (cmd->input_file) {
            int fd = open(cmd->input_file, O_RDONLY);
            if (fd < 0) {
                printf("%s: %s\n", cmd->input_file, strerror(errno));
                exit(1);
            }
            dup2(fd, STDIN_FILENO);
            close(fd);
        }

        /* Перенаправление вывода */
        if (cmd->output_file) {
            int flags = O_WRONLY | O_CREAT;
            if (cmd->append) {
                flags |= O_APPEND;
            } else {
                flags |= O_TRUNC;
            }
            int fd = open(cmd->output_file, flags, 0644);
            if (fd < 0) {
                printf("%s: %s\n", cmd->output_file, strerror(errno));
                exit(1);
            }
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            close(fd);
        }

        /* Выполняем команду */
        execvp(cmd->args[0], cmd->args);

        /* Если exec вернулся - ошибка */
        printf("%s: command not found\n", cmd->args[0]);
        exit(127);
    }

    /* Родительский процесс */
    if (cmd->background) {
        printf("[%d]\n", pid);
        return 0;
    }

    int status;
    waitpid(pid, &status, 0);

    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return 1;
}

int execute_pipeline(char **commands, int count) {
    if (count == 0) return 0;

    if (count == 1) {
        /* Одна команда - просто выполняем */
        command_t cmd;
        parse_command(commands[0], &cmd);
        int result = execute_command(&cmd);
        command_free(&cmd);
        return result;
    }

    /* Несколько команд - создаём пайпы */
    int pipefds[2 * (count - 1)];

    for (int i = 0; i < count - 1; i++) {
        if (pipe(pipefds + i * 2) < 0) {
            printf("pipe: %s\n", strerror(errno));
            return 1;
        }
    }

    /* Выполняем каждую команду */
    for (int i = 0; i < count; i++) {
        pid_t pid = fork();

        if (pid < 0) {
            printf("fork: %s\n", strerror(errno));
            return 1;
        }

        if (pid == 0) {
            /* Перенаправляем stdin */
            if (i > 0) {
                dup2(pipefds[(i - 1) * 2], STDIN_FILENO);
            }

            /* Перенаправляем stdout */
            if (i < count - 1) {
                dup2(pipefds[i * 2 + 1], STDOUT_FILENO);
            }

            /* Закрываем все пайпы */
            for (int j = 0; j < 2 * (count - 1); j++) {
                close(pipefds[j]);
            }

            /* Парсим и выполняем команду */
            command_t cmd;
            parse_command(commands[i], &cmd);

            execvp(cmd.args[0], cmd.args);
            printf("%s: command not found\n", cmd.args[0]);
            exit(127);
        }
    }

    /* Родитель закрывает все пайпы */
    for (int i = 0; i < 2 * (count - 1); i++) {
        close(pipefds[i]);
    }

    /* Ждём завершения всех процессов */
    int status;
    int result = 0;
    for (int i = 0; i < count; i++) {
        waitpid(-1, &status, 0);
        if (WIFEXITED(status)) {
            result = WEXITSTATUS(status);
        }
    }

    return result;
}

/* ============================================================
   ОБРАБОТКА ВВОДА
   ============================================================ */

void print_prompt(void) {
    char cwd[256];
    if (getcwd(cwd, sizeof(cwd))) {
        /* Сокращаем домашнюю директорию */
        const char *home = getenv("HOME");
        if (home && strncmp(cwd, home, strlen(home)) == 0) {
            printf(ANSI_FG_CYAN "~%s" ANSI_RESET, cwd + strlen(home));
        } else {
            printf(ANSI_FG_CYAN "%s" ANSI_RESET, cwd);
        }
    }
    printf(ANSI_FG_GREEN " $ " ANSI_RESET);
}

int read_input(char *input, int max_len) {
    int pos = 0;
    int c;

    while ((c = getchar()) != EOF) {
        if (c == '\n') {
            input[pos] = '\0';
            return pos;
        }

        if (c == '\t') {
            /* Табуляция - автодополнение */
            input[pos] = '\0';
            int completed = complete(input, pos);
            if (completed > 1) {
                /* Несколько вариантов - перерисовываем приглашение */
                printf("\n");
                print_prompt();
                printf("%s", input);
            }
            pos = strlen(input);
            continue;
        }

        if (c == 27) {
            /* ESC последовательность (стрелки) */
            c = getchar();
            if (c == '[') {
                c = getchar();
                if (c == 'A') {
                    /* Стрелка вверх - история назад */
                    if (pos > 0) {
                        printf("\r");
                        for (int i = 0; i < pos; i++) printf(" ");
                        printf("\r");
                        print_prompt();
                    }
                    const char *cmd = history_get_prev();
                    strncpy(input, cmd, max_len - 1);
                    input[max_len - 1] = '\0';
                    pos = strlen(input);
                    printf("%s", input);
                    continue;
                }
                if (c == 'B') {
                    /* Стрелка вниз - история вперёд */
                    if (pos > 0) {
                        printf("\r");
                        for (int i = 0; i < pos; i++) printf(" ");
                        printf("\r");
                        print_prompt();
                    }
                    const char *cmd = history_get_next();
                    strncpy(input, cmd, max_len - 1);
                    input[max_len - 1] = '\0';
                    pos = strlen(input);
                    printf("%s", input);
                    continue;
                }
            }
            continue;
        }

        if (c == 127 || c == '\b') {
            /* Backspace */
            if (pos > 0) {
                pos--;
                printf("\b \b");
            }
            continue;
        }

        if (c >= 32 && c < 127 && pos < max_len - 1) {
            input[pos++] = c;
            putchar(c);
        }
    }

    input[pos] = '\0';
    return pos;
}

/* ============================================================
   MAIN
   ============================================================ */

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    char input[MAX_INPUT_LEN];

    /* Приветствие */
    printf(ANSI_FG_CYAN);
    printf("  _____                _   _           _     \n");
    printf(" |_   _|__ _ __ _  __| | | |_ ___ ___| |__  \n");
    printf("   | |/ -_) '_| || |/ _` | |  _/ -_) '_| '_ \\ \n");
    printf("   |_|\\___| |  \\_, |\\__,_| |_|\\___| |_|_.__/ \n");
    printf("                |__/                        \n");
    printf(ANSI_RESET);
    printf(ANSI_FG_YELLOW "  genesisOS Shell v1.0\n" ANSI_RESET);
    printf("  Наберите 'help' для справки\n\n");

    /* Основной цикл */
    while (1) {
        print_prompt();

        int len = read_input(input, MAX_INPUT_LEN);

        if (len == 0) {
            continue;
        }

        /* Добавляем в историю */
        history_add(input);

        /* Парсим пайпы */
        char *commands[MAX_ARGS];
        int cmd_count = parse_pipes(input, commands);

        /* Выполняем конвейер */
        execute_pipeline(commands, cmd_count);

        /* Освобождаем память */
        for (int i = 0; i < cmd_count; i++) {
            free(commands[i]);
        }
    }

    return 0;
}
