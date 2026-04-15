/*
 * genesisOS — Text Browser
 * Текстовый браузер (links/lynx-подобный)
 * Поддержка HTTP/1.1 и базового HTML
 * Лицензия: MIT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

/* ============================================================
   КОНСТАНТЫ И ТИПЫ
   ============================================================ */

#define MAX_URL_LEN      512
#define MAX_RESPONSE     65536
#define MAX_LINKS        64
#define MAX_HISTORY      16

/* ANSI цвета для браузера */
#define LINK_COLOR      "\033[36m"      /* Cyan для ссылок */
#define TITLE_COLOR     "\033[1;33m"    /* Yellow bold для заголовков */
#define TEXT_COLOR      "\033[0m"       /* Default для текста */
#define SELECTED_COLOR  "\033[7m"       /* Inverted для выбранной ссылки */

/* Структура ссылки */
typedef struct {
    char url[MAX_URL_LEN];
    char text[128];
    int y;          /* позиция на экране */
    bool visible;
} link_t;

/* Состояние браузера */
typedef struct {
    char current_url[MAX_URL_LEN];
    char page_title[256];
    char *content;
    size_t content_len;
    link_t links[MAX_LINKS];
    int link_count;
    int selected_link;
    char *history[MAX_HISTORY];
    int history_pos;
    int scroll;
    int lines;
} browser_state_t;

/* ============================================================
   ГЛОБАЛЬНЫЕ ПЕРЕМЕННЫЕ
   ============================================================ */

static browser_state_t state;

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

void ansi_bold(void) {
    printf("\033[1m");
}

/* ============================================================
   HTTP КЛИЕНТ
   ============================================================ */

int http_connect(const char *host, int port) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        return -1;
    }

    struct hostent *server = gethostbyname(host);
    if (!server) {
        close(sock);
        return -1;
    }

    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(serv_addr));
    serv_addr.sin_family = AF_INET;
    memcpy(&serv_addr.sin_addr.s_addr, server->h_addr, server->h_length);
    serv_addr.sin_port = htons(port);

    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        close(sock);
        return -1;
    }

    return sock;
}

char* http_get(const char *url, size_t *len) {
    char host[256];
    char path[256];
    int port = 80;

    /* Парсим URL */
    if (strncmp(url, "http://", 7) == 0) {
        url += 7;
    }

    char *port_sep = strchr(url, ':');
    char *path_sep = strchr(url, '/');

    if (port_sep && (!path_sep || port_sep < path_sep)) {
        int host_len = port_sep - url;
        if (host_len > 255) host_len = 255;
        strncpy(host, url, host_len);
        host[host_len] = '\0';
        sscanf(port_sep + 1, "%d", &port);
    } else {
        int host_len = path_sep ? (path_sep - url) : strlen(url);
        if (host_len > 255) host_len = 255;
        strncpy(host, url, host_len);
        host[host_len] = '\0';
    }

    if (path_sep) {
        strncpy(path, path_sep, 255);
        path[255] = '\0';
    } else {
        strcpy(path, "/");
    }

    /* Создаём сокет */
    int sock = http_connect(host, port);
    if (sock < 0) {
        printf("Ошибка подключения к %s:%d\n", host, port);
        return NULL;
    }

    /* Отправляем HTTP запрос */
    char request[1024];
    snprintf(request, sizeof(request),
        "GET %s HTTP/1.1\r\n"
        "Host: %s\r\n"
        "User-Agent: genesisOS-browser/1.0\r\n"
        "Accept: text/html,text/plain,*/*\r\n"
        "Connection: close\r\n"
        "\r\n",
        path, host);

    send(sock, request, strlen(request), 0);

    /* Читаем ответ */
    char *response = malloc(MAX_RESPONSE);
    if (!response) {
        close(sock);
        return NULL;
    }

    size_t total = 0;
    char buffer[1024];
    ssize_t n;

    while ((n = recv(sock, buffer, sizeof(buffer) - 1, 0)) > 0) {
        if (total + n >= MAX_RESPONSE - 1) break;
        memcpy(response + total, buffer, n);
        total += n;
    }
    response[total] = '\0';

    close(sock);

    /* Пропускаем HTTP заголовки */
    char *body = strstr(response, "\r\n\r\n");
    if (!body) {
        body = strstr(response, "\n\n");
        if (body) body += 2;
        else body = response;
    } else {
        body += 4;
    }

    size_t header_len = body - response;
    *len = total - header_len;

    /* Копируем только тело */
    char *result = malloc(*len + 1);
    memcpy(result, body, *len);
    result[*len] = '\0';

    free(response);
    return result;
}

/* ============================================================
   HTML ПАРСЕР
   ============================================================ */

void html_decode(char *str) {
    char *src = str;
    char *dst = str;

    while (*src) {
        if (*src == '&') {
            if (strncmp(src + 1, "nbsp;", 5) == 0) {
                *dst++ = ' ';
                src += 6;
            } else if (strncmp(src + 1, "lt;", 3) == 0) {
                *dst++ = '<';
                src += 4;
            } else if (strncmp(src + 1, "gt;", 3) == 0) {
                *dst++ = '>';
                src += 4;
            } else if (strncmp(src + 1, "amp;", 4) == 0) {
                *dst++ = '&';
                src += 5;
            } else if (strncmp(src + 1, "quot;", 5) == 0) {
                *dst++ = '"';
                src += 6;
            } else {
                *dst++ = *src++;
            }
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

void strip_tags(char *html, char *output, size_t out_size) {
    bool in_tag = false;
    bool in_script = false;
    bool in_style = false;
    size_t pos = 0;

    state.link_count = 0;
    state.scroll = 0;

    while (*html && pos < out_size - 1) {
        if (*html == '<') {
            in_tag = true;

            /* Проверяем на теги script и style */
            if (strncasecmp(html, "<script", 7) == 0) in_script = true;
            if (strncasecmp(html, "</script>", 9) == 0) in_script = false;
            if (strncasecmp(html, "<style", 6) == 0) in_style = true;
            if (strncasecmp(html, "</style>", 8) == 0) in_style = false;

            /* Проверяем тег title */
            if (strncasecmp(html, "<title>", 7) == 0) {
                char *end = strcasestr(html, "</title>");
                if (end) {
                    int len = end - html - 7;
                    if (len < 255) {
                        strncpy(state.page_title, html + 7, len);
                        state.page_title[len] = '\0';
                        html_decode(state.page_title);
                    }
                }
            }

            /* Проверяем тег a (ссылка) */
            if (strncasecmp(html, "<a ", 3) == 0 && state.link_count < MAX_LINKS) {
                char *href = strstr(html, "href=\"");
                if (href) {
                    href += 6;
                    char *end_quote = strchr(href, '"');
                    if (end_quote && (end_quote - href) < MAX_URL_LEN - 1) {
                        int link_len = end_quote - href;
                        strncpy(state.links[state.link_count].url, href, link_len);
                        state.links[state.link_count].url[link_len] = '\0';
                        state.links[state.link_count].y = state.lines;
                        state.links[state.link_count].visible = true;

                        /* Текст ссылки - следующий текст */
                        char *text_start = strchr(end_quote, '>');
                        if (text_start) {
                            text_start++;
                            char *text_end = strcasestr(text_start, "</a>");
                            if (text_end && (text_end - text_start) < 127) {
                                int text_len = text_end - text_start;
                                strncpy(state.links[state.link_count].text, text_start, text_len);
                                state.links[state.link_count].text[text_len] = '\0';
                                html_decode(state.links[state.link_count].text);
                            }
                        }

                        state.link_count++;
                    }
                }
            }

            /* Проверяем заголовки для подсветки */
            if (strncasecmp(html, "<h1>", 4) == 0 ||
                strncasecmp(html, "<h2>", 4) == 0 ||
                strncasecmp(html, "<h3>", 4) == 0) {
                printf(TITLE_COLOR);
            }

        } else if (*html == '>') {
            in_tag = false;
            if (strncasecmp(html - 6, "</h1>", 5) == 0 ||
                strncasecmp(html - 6, "</h2>", 5) == 0 ||
                strncasecmp(html - 6, "</h3>", 5) == 0) {
                printf(TEXT_COLOR);
            }

        } else if (!in_tag && !in_script && !in_style) {
            if (*html == '&') {
                /* HTML entity */
                if (strncmp(html + 1, "nbsp;", 5) == 0) {
                    output[pos++] = ' ';
                    html += 5;
                } else if (strncmp(html + 1, "lt;", 3) == 0) {
                    output[pos++] = '<';
                    html += 3;
                } else if (strncmp(html + 1, "gt;", 3) == 0) {
                    output[pos++] = '>';
                    html += 3;
                } else if (strncmp(html + 1, "amp;", 4) == 0) {
                    output[pos++] = '&';
                    html += 4;
                } else {
                    output[pos++] = *html;
                    html++;
                }
            } else {
                output[pos++] = *html;
                html++;

                if (*(html - 1) == '\n') {
                    state.lines++;
                }
            }
        } else {
            html++;
        }
    }

    output[pos] = '\0';
}

/* ============================================================
   ОТОБРАЖЕНИЕ СТРАНИЦЫ
   ============================================================ */

void render_page(void) {
    ansi_clear();

    /* Заголовок */
    printf(TITLE_COLOR);
    printf("genesisOS Browser\n");
    printf("=================\n");
    ansi_reset();

    /* URL */
    printf("URL: %s\n", state.current_url);
    printf("\n");

    if (state.page_title[0]) {
        printf(TITLE_COLOR "%s\n" TEXT_COLOR, state.title);
        printf("\n");
    }

    /* Контент */
    if (state.content) {
        char *display = malloc(MAX_RESPONSE);
        if (display) {
            strip_tags(state.content, display, MAX_RESPONSE);

            /* Показываем контент с учётом скролла */
            char *line = strtok(display, "\n");
            int line_num = 0;
            int display_lines = 0;

            while (line) {
                if (line_num >= state.scroll) {
                    /* Проверяем, является ли строка ссылкой */
                    bool is_link = false;
                    for (int i = 0; i < state.link_count; i++) {
                        if (state.links[i].visible && state.links[i].y == line_num) {
                            if (i == state.selected_link) {
                                printf(SELECTED_COLOR);
                            } else {
                                printf(LINK_COLOR);
                            }
                            is_link = true;
                            break;
                        }
                    }

                    printf("%s", line);

                    if (is_link) {
                        ansi_reset();
                    }

                    printf("\n");
                    display_lines++;

                    if (display_lines >= 20) break;
                }
                line = strtok(NULL, "\n");
                line_num++;
            }

            free(display);
        }
    }

    /* Ссылки внизу */
    printf("\n" TITLE_COLOR "Links:" TEXT_COLOR "\n");
    int link_display = 0;
    for (int i = 0; i < state.link_count && link_display < 10; i++) {
        if (state.links[i].visible) {
            if (i == state.selected_link) {
                printf(SELECTED_COLOR);
            } else {
                printf(LINK_COLOR);
            }
            printf("  [%d] %s\n", i + 1,
                   state.links[i].text[0] ? state.links[i].text : state.links[i].url);
            ansi_reset();
            link_display++;
        }
    }

    /* Подсказки */
    printf("\n" TITLE_COLOR "Controls:" TEXT_COLOR "\n");
    printf("  j/k, стрелки - навигация\n");
    printf("  Enter       - перейти по ссылке\n");
    printf("  u           - ввести URL\n");
    printf("  b           - назад\n");
    printf("  q           - выход\n");
}

/* ============================================================
   НАВИГАЦИЯ
   ============================================================ */

void navigate_link(int link_num) {
    if (link_num < 0 || link_num >= state.link_count) return;
    if (!state.links[link_num].visible) return;

    char *url = state.links[link_num].url;

    /* Абсолютный или относительный URL */
    if (strncmp(url, "http://", 7) != 0 &&
        strncmp(url, "https://", 8) != 0) {
        /* Относительный URL - добавляем текущий хост */
        /* Упрощённая реализация */
    }

    /* Добавляем в историю */
    if (state.history_pos < MAX_HISTORY - 1) {
        state.history[++state.history_pos] = strdup(state.current_url);
    }

    /* Загружаем страницу */
    size_t len;
    char *content = http_get(url, &len);
    if (content) {
        if (state.content) free(state.content);
        state.content = content;
        state.content_len = len;
        strncpy(state.current_url, url, MAX_URL_LEN - 1);
        state.current_url[MAX_URL_LEN - 1] = '\0';
        state.selected_link = 0;
        state.scroll = 0;
        state.page_title[0] = '\0';
    }

    render_page();
}

void go_back(void) {
    if (state.history_pos > 0) {
        state.history_pos--;
        char *url = state.history[state.history_pos];

        size_t len;
        char *content = http_get(url, &len);
        if (content) {
            if (state.content) free(state.content);
            state.content = content;
            state.content_len = len;
            strncpy(state.current_url, url, MAX_URL_LEN - 1);
            state.current_url[MAX_URL_LEN - 1] = '\0';
            state.selected_link = 0;
            state.scroll = 0;
            state.page_title[0] = '\0';
        }

        render_page();
    }
}

/* ============================================================
   MAIN
   ============================================================ */

int main(int argc, char *argv[]) {
    /* Инициализация состояния */
    memset(&state, 0, sizeof(state));
    strcpy(state.current_url, "about:blank");
    state.selected_link = 0;

    ansi_clear();
    printf(TITLE_COLOR);
    printf("  _____                     _             _   \n");
    printf(" |_   _|__ _ __ _  __ _  | |_ ___  _ __| |_ \n");
    printf("   | |/ -_) '_| | |/ _` | |  _/ _ \\| '__| __|\n");
    printf("   |_|\\___| |  |___\\__,_|  |_|\\___/|_|   |\\__|\n");
    printf("\n");
    printf("  genesisOS Text Browser v1.0\n");
    printf("  Нажмите 'u' для ввода URL или Enter для продолжения\n");
    printf(TEXT_COLOR);

    /* Загружаем стартовую страницу если передан аргумент */
    if (argc > 1) {
        strncpy(state.current_url, argv[1], MAX_URL_LEN - 1);
        size_t len;
        state.content = http_get(state.current_url, &len);
        state.content_len = len;
    } else {
        /* Приветственная страница */
        state.content = strdup(
            "<html><head><title>genesisOS Browser</title></head><body>\n"
            "<h1>Добро пожаловать!</h1>\n"
            "<p>Это текстовый браузер genesisOS.</p>\n"
            "<p>Вы можете:</p>\n"
            "<ul>\n"
            "<li>Нажать <a href=\"/\">u</a> для ввода URL</li>\n"
            "<li>Использовать стрелки j/k для навигации</li>\n"
            "<li>Нажать Enter для перехода по ссылке</li>\n"
            "<li>Нажать b для возврата назад</li>\n"
            "<li>Нажать q для выхода</li>\n"
            "</ul>\n"
            "<p>Попробуйте ввести URL!</p>\n"
            "</body></html>"
        );
        state.content_len = strlen(state.content);
    }

    render_page();

    /* Основной цикл */
    while (1) {
        int c = getchar();

        switch (c) {
            case 'q':
            case 'Q':
                printf("\nДо свидания!\n");
                return 0;

            case 'j':
            case 'J':
            case '\033': {
                /* Стрелка вниз */
                getchar(); /* пропускаем [ */
                getchar(); /* пропускаем B */

                if (state.selected_link < state.link_count - 1) {
                    state.selected_link++;
                    /* Скролл если выбранная ссылка вне экрана */
                    if (state.selected_link > state.scroll + 9) {
                        state.scroll = state.selected_link - 9;
                    }
                    render_page();
                }
                break;
            }

            case 'k':
            case 'K':
            case '\033': {
                /* Стрелка вверх */
                getchar(); /* пропускаем [ */
                getchar(); /* пропускаем A */

                if (state.selected_link > 0) {
                    state.selected_link--;
                    if (state.selected_link < state.scroll) {
                        state.scroll = state.selected_link;
                    }
                    render_page();
                }
                break;
            }

            case '\n':
            case '\r':
                if (state.selected_link >= 0 && state.selected_link < state.link_count) {
                    navigate_link(state.selected_link);
                }
                break;

            case 'u':
            case 'U': {
                printf("\nВведите URL: ");
                char url[MAX_URL_LEN];
                if (fgets(url, sizeof(url), stdin)) {
                    url[strcspn(url, "\n")] = 0;
                    if (url[0]) {
                        /* Добавляем http:// если нет протокола */
                        if (strncmp(url, "http://", 7) != 0 &&
                            strncmp(url, "https://", 8) != 0) {
                            char full_url[MAX_URL_LEN];
                            snprintf(full_url, sizeof(full_url), "http://%s", url);
                            strncpy(url, full_url, MAX_URL_LEN - 1);
                        }

                        size_t len;
                        char *content = http_get(url, &len);
                        if (content) {
                            if (state.content) free(state.content);
                            state.content = content;
                            state.content_len = len;
                            strncpy(state.current_url, url, MAX_URL_LEN - 1);
                            state.current_url[MAX_URL_LEN - 1] = '\0';
                            state.selected_link = 0;
                            state.scroll = 0;
                            state.page_title[0] = '\0';
                        } else {
                            printf("Ошибка загрузки страницы\n");
                        }
                        render_page();
                    }
                }
                break;
            }

            case 'b':
            case 'B':
                go_back();
                break;

            default:
                break;
        }
    }

    if (state.content) free(state.content);
    return 0;
}
