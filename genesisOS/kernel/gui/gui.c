/*
 * genesisOS — GUI Implementation
 * Реализация подсистемы графического интерфейса
 * Лицензия: MIT
 */

#include "gui.h"
#include "../drivers/vesa.h"
#include <string.h>

/* ============================================================
   ГЛОБАЛЬНОЕ СОСТОЯНИЕ
   ============================================================ */

static bool gui_initialized = false;
static window_t *windows[GUI_MAX_WINDOWS];
static u32 window_count = 0;
static window_t *focused_window = NULL;

static desktop_icon_t desktop_icons[GUI_MAX_ICONS];
static u32 icon_count = 0;

static taskbar_button_t taskbar_buttons[GUI_MAX_WINDOWS];
static u32 taskbar_button_count = 0;

static context_menu_t active_context_menu;
static bool context_menu_active = false;

static mouse_state_t mouse_state;
static bool mouse_visible = true;

static desktop_icon_t *dragged_icon = NULL;
static point_t drag_start_pos = {0, 0};

static u32 screen_width = 0;
static u32 screen_height = 0;

/* ============================================================
   УТИЛИТЫ
   ============================================================ */

bool gui_point_in_rect(s32 x, s32 y, const rect_t *rect) {
    return (x >= rect->x && x < rect->x + rect->w &&
            y >= rect->y && y < rect->y + rect->h);
}

bool gui_rects_intersect(const rect_t *a, const rect_t *b) {
    return !(a->x + a->w <= b->x || b->x + b->w <= a->x ||
             a->y + a->h <= b->y || b->y + b->h <= a->y);
}

/* ============================================================
   ИНИЦИАЛИЗАЦИЯ
   ============================================================ */

void gui_init(void) {
    if (gui_initialized) return;

    /* Получаем размер экрана */
    vesa_get_size(&screen_width, &screen_height);

    /* Инициализация рабочего стола */
    gui_desktop_init();

    /* Инициализация панели задач */
    gui_taskbar_init();

    /* Инициализация контекстного меню */
    gui_context_menu_init(&active_context_menu);

    /* Начальное состояние мыши */
    mouse_state.pos.x = screen_width / 2;
    mouse_state.pos.y = screen_height / 2;
    mouse_state.prev_pos = mouse_state.pos;
    mouse_state.buttons[0] = false;
    mouse_state.buttons[1] = false;
    mouse_state.buttons[2] = false;
    mouse_state.clicked = false;
    mouse_state.dbl_clicked = false;
    mouse_state.wheel = 0;

    gui_initialized = true;
    kprintf("[GUI] Initialized: %ux%u\n", screen_width, screen_height);
}

void gui_shutdown(void) {
    if (!gui_initialized) return;

    for (u32 i = 0; i < window_count; i++) {
        if (windows[i]) {
            kfree(windows[i]);
            windows[i] = NULL;
        }
    }
    window_count = 0;
    focused_window = NULL;

    gui_initialized = false;
}

/* ============================================================
   ОСНОВНОЙ ЦИКЛ
   ============================================================ */

void gui_update(void) {
    if (!gui_initialized) return;

    mouse_state.prev_pos = mouse_state.pos;

    if (dragged_icon && mouse_state.buttons[MOUSE_BUTTON_LEFT]) {
        gui_drag_move(mouse_state.pos.x, mouse_state.pos.y);
    }

    mouse_state.clicked = false;
    mouse_state.dbl_clicked = false;
    mouse_state.wheel = 0;
}

void gui_render(void) {
    if (!gui_initialized) return;

    gui_desktop_render();

    for (u32 i = 0; i < window_count; i++) {
        if (windows[i] && windows[i]->visible && !windows[i]->minimized) {
            gui_window_render(windows[i]);
        }
    }

    if (dragged_icon) {
        gui_icon_render(dragged_icon);
    }

    if (context_menu_active) {
        gui_context_menu_render(&active_context_menu);
    }

    gui_taskbar_render();

    if (mouse_visible) {
        gui_mouse_render();
    }
}

/* ============================================================
   ОБРАБОТКА СОБЫТИЙ
   ============================================================ */

void gui_handle_mouse_move(s32 x, s32 y) {
    if (!gui_initialized) return;

    mouse_state.pos.x = x;
    mouse_state.pos.y = y;

    if (mouse_state.pos.x < 0) mouse_state.pos.x = 0;
    if (mouse_state.pos.y < 0) mouse_state.pos.y = 0;
    if ((u32)mouse_state.pos.x >= screen_width) mouse_state.pos.x = screen_width - 1;
    if ((u32)mouse_state.pos.y >= screen_height) mouse_state.pos.y = screen_height - 1;
}

void gui_handle_mouse_down(mouse_button_t button, s32 x, s32 y) {
    if (!gui_initialized) return;

    mouse_state.pos.x = x;
    mouse_state.pos.y = y;
    mouse_state.buttons[button] = true;

    gui_hit_test_t hit = gui_hit_test(x, y);

    switch (button) {
        case MOUSE_BUTTON_LEFT:
            if (hit.type == GUI_TARGET_DESKTIC) {
                desktop_icon_t *icon = (desktop_icon_t *)hit.object;
                gui_icon_set_selected(icon, true);
                gui_set_focus(NULL);

                static u32 last_click_time = 0;
                u32 now = ticks;
                if (now - last_click_time < 500 && icon == last_clicked_icon) {
                    mouse_state.dbl_clicked = true;
                    gui_desktop_launch_icon(icon);
                }
                last_click_time = now;
                last_clicked_icon = icon;

            } else if (hit.type == GUI_TARGET_WINDOW) {
                window_t *win = (window_t *)hit.object;
                gui_window_focus(win);
                win->dragging = true;
                win->drag_offset.x = x - win->bounds.x;
                win->drag_offset.y = y - win->bounds.y;

            } else if (hit.type == GUI_TARGET_TASKBAR) {
                gui_taskbar_click(x, y);
            }
            break;

        case MOUSE_BUTTON_RIGHT:
            if (hit.type == GUI_TARGET_DESKTIC) {
                gui_icon_set_selected((desktop_icon_t *)hit.object, true);
            }
            gui_context_menu_show(&active_context_menu, x, y);
            break;

        default:
            break;
    }
}

void gui_handle_mouse_up(mouse_button_t button, s32 x, s32 y) {
    if (!gui_initialized) return;

    mouse_state.pos.x = x;
    mouse_state.pos.y = y;
    mouse_state.buttons[button] = false;

    if (button == MOUSE_BUTTON_LEFT) {
        if (dragged_icon) {
            gui_drag_end();
        }

        for (u32 i = 0; i < window_count; i++) {
            windows[i]->dragging = false;
        }
    }

    if (context_menu_active) {
        if (gui_context_menu_handle_click(&active_context_menu, x, y)) {
            gui_context_menu_hide(&active_context_menu);
        }
    }

    mouse_state.clicked = true;
}

void gui_handle_key_down(u32 key_code) {
    if (!gui_initialized || !focused_window) return;
    (void)key_code;
}

void gui_handle_key_up(u32 key_code) {
    (void)key_code;
}

static desktop_icon_t *last_clicked_icon = NULL;

/* ============================================================
   ОКНА
   ============================================================ */

window_t* gui_window_create(const char *title, s32 x, s32 y, s32 w, s32 h) {
    if (window_count >= GUI_MAX_WINDOWS) return NULL;

    window_t *win = (window_t *)kmalloc(sizeof(window_t));
    if (!win) return NULL;

    kstrncpy(win->title, title, sizeof(win->title) - 1);
    win->title[sizeof(win->title) - 1] = '\0';

    win->bounds.x = x;
    win->bounds.y = y;
    win->bounds.w = w;
    win->bounds.h = h;

    win->client_area.x = x + 2;
    win->client_area.y = y + 24;
    win->client_area.w = w - 4;
    win->client_area.h = h - 26;

    win->visible = false;
    win->focused = false;
    win->minimized = false;
    win->dragging = false;
    win->resizing = false;
    win->drag_offset.x = 0;
    win->drag_offset.y = 0;

    win->border_color = COLOR_BORDER;
    win->title_color = COLOR_ACCENT;
    win->bg_color = COLOR_WINDOW_BG;

    windows[window_count++] = win;
    gui_taskbar_add_window(win);

    return win;
}

void gui_window_destroy(window_t *win) {
    if (!win) return;

    gui_taskbar_remove_window(win);

    for (u32 i = 0; i < window_count; i++) {
        if (windows[i] == win) {
            for (u32 j = i; j < window_count - 1; j++) {
                windows[j] = windows[j + 1];
            }
            window_count--;
            break;
        }
    }

    if (focused_window == win) {
        focused_window = NULL;
    }

    kfree(win);
}

void gui_window_show(window_t *win) {
    if (!win) return;
    win->visible = true;
    gui_window_focus(win);
    gui_taskbar_update_window(win);
}

void gui_window_hide(window_t *win) {
    if (!win) return;
    win->visible = false;
    if (focused_window == win) {
        focused_window = NULL;
    }
    gui_taskbar_update_window(win);
}

void gui_window_focus(window_t *win) {
    if (focused_window == win) return;

    if (focused_window) {
        focused_window->focused = false;
    }

    focused_window = win;

    if (win) {
        win->focused = true;

        for (u32 i = 0; i < window_count; i++) {
            if (windows[i] == win) {
                for (u32 j = i; j < window_count - 1; j++) {
                    windows[j] = windows[j + 1];
                }
                windows[window_count - 1] = win;
                break;
            }
        }
    }

    gui_taskbar_update_window(win);
}

void gui_window_move(window_t *win, s32 x, s32 y) {
    if (!win) return;
    win->bounds.x = x;
    win->bounds.y = y;
    win->client_area.x = x + 2;
    win->client_area.y = y + 24;
}

void gui_window_resize(window_t *win, s32 w, s32 h) {
    if (!win) return;
    win->bounds.w = w;
    win->bounds.h = h;
    win->client_area.w = w - 4;
    win->client_area.h = h - 26;
}

void gui_window_minimize(window_t *win) {
    if (!win) return;
    win->minimized = true;
    gui_taskbar_update_window(win);
}

void gui_window_restore(window_t *win) {
    if (!win) return;
    win->minimized = false;
    gui_window_focus(win);
    gui_taskbar_update_window(win);
}

void gui_window_render(window_t *win) {
    if (!win || !win->visible) return;

    u32 bg = win->bg_color;
    u32 border = win->border_color;
    u32 title_bg = win->focused ? win->title_color : COLOR_PANEL;

    /* Тень */
    vesa_rect(win->bounds.x + 4, win->bounds.y + 4,
              win->bounds.w, win->bounds.h, RGB(0, 0, 0));

    /* Фон окна */
    vesa_rect(win->bounds.x, win->bounds.y,
              win->bounds.w, win->bounds.h, bg);

    /* Заголовок */
    vesa_rect(win->bounds.x, win->bounds.y,
              win->bounds.w, 24, title_bg);

    /* Границы */
    vesa_rect(win->bounds.x, win->bounds.y,
              win->bounds.w, 1, border);
    vesa_rect(win->bounds.x, win->bounds.y + win->bounds.h - 1,
              win->bounds.w, 1, border);
    vesa_rect(win->bounds.x, win->bounds.y,
              1, win->bounds.h, border);
    vesa_rect(win->bounds.x + win->bounds.w - 1, win->bounds.y,
              1, win->bounds.h, border);

    /* Кнопка закрытия (X) */
    vesa_rect(win->bounds.x + win->bounds.w - 20, win->bounds.y + 4,
              16, 16, COLOR_DANGER);

    /* Кнопка минимизации (-) */
    vesa_rect(win->bounds.x + win->bounds.w - 40, win->bounds.y + 4,
              16, 16, COLOR_WARN);
}

/* ============================================================
   РАБОЧИЙ СТОЛ
   ============================================================ */

void gui_desktop_init(void) {
    icon_count = 0;

    gui_desktop_add_icon("Terminal", "/bin/shell", 32, 32, COLOR_ACCENT);
    gui_desktop_add_icon("Files", "/bin/filemanager", 32, 120, COLOR_ACCENT2);
    gui_desktop_add_icon("Browser", "/bin/browser", 32, 208, RGB(100, 150, 255));
}

void gui_desktop_render(void) {
    vesa_fill(COLOR_BG);

    for (u32 i = 0; i < icon_count; i++) {
        if (desktop_icons[i].visible) {
            gui_icon_render(&desktop_icons[i]);
        }
    }
}

void gui_desktop_add_icon(const char *name, const char *exec_path, s32 x, s32 y, u32 color) {
    if (icon_count >= GUI_MAX_ICONS) return;

    desktop_icon_t *icon = &desktop_icons[icon_count++];

    kstrncpy(icon->name, name, sizeof(icon->name) - 1);
    icon->name[sizeof(icon->name) - 1] = '\0';

    kstrncpy(icon->exec_path, exec_path, sizeof(icon->exec_path) - 1);
    icon->exec_path[sizeof(icon->exec_path) - 1] = '\0';

    icon->bounds.x = x;
    icon->bounds.y = y;
    icon->bounds.w = 48;
    icon->bounds.h = 48;

    icon->color = color;
    icon->visible = true;
    icon->selected = false;
    icon->dragging = false;
}

desktop_icon_t* gui_desktop_hit_test(s32 x, s32 y) {
    for (u32 i = 0; i < icon_count; i++) {
        if (desktop_icons[i].visible && gui_point_in_rect(x, y, &desktop_icons[i].bounds)) {
            return &desktop_icons[i];
        }
    }
    return NULL;
}

void gui_desktop_launch_icon(desktop_icon_t *icon) {
    if (!icon || !icon->exec_path[0]) return;

    kprintf("[GUI] Launching: %s\n", icon->exec_path);
    elf_spawn(icon->exec_path, icon->name);
}

/* ============================================================
   ИКОНКИ
   ============================================================ */

void gui_icon_render(desktop_icon_t *icon) {
    if (!icon || !icon->visible) return;

    vesa_rect(icon->bounds.x, icon->bounds.y,
              icon->bounds.w, icon->bounds.h,
              icon->color);

    if (icon->selected) {
        vesa_rect(icon->bounds.x - 2, icon->bounds.y - 2,
                  icon->bounds.w + 4, icon->bounds.h + 4,
                  COLOR_WHITE);
    }

    if (icon->dragging) {
        vesa_rect(icon->bounds.x + 4, icon->bounds.y + 4,
                  icon->bounds.w, icon->bounds.h,
                  COLOR_BG);
    }
}

void gui_icon_set_selected(desktop_icon_t *icon, bool selected) {
    if (!icon) return;

    for (u32 i = 0; i < icon_count; i++) {
        desktop_icons[i].selected = false;
    }

    icon->selected = selected;
}

/* ============================================================
   ПАНЕЛЬ ЗАДАЧ
   ============================================================ */

void gui_taskbar_init(void) {
    taskbar_button_count = 0;
}

void gui_taskbar_render(void) {
    s32 taskbar_y = screen_height - TASKBAR_HEIGHT;

    vesa_rect(0, taskbar_y, screen_width, TASKBAR_HEIGHT, COLOR_PANEL);
    vesa_hline(0, taskbar_y, screen_width, COLOR_BORDER);

    for (u32 i = 0; i < taskbar_button_count; i++) {
        taskbar_button_t *btn = &taskbar_buttons[i];

        u32 btn_color = btn->active ? COLOR_ACCENT : (btn->hovered ? COLOR_BORDER : COLOR_PANEL);
        vesa_rect(btn->bounds.x, btn->bounds.y,
                  btn->bounds.w, btn->bounds.h, btn_color);

        vesa_rect(btn->bounds.x, btn->bounds.y,
                  btn->bounds.w, 1, COLOR_BORDER);
        vesa_rect(btn->bounds.x, btn->bounds.y + btn->bounds.h - 1,
                  btn->bounds.w, 1, COLOR_BORDER);
    }
}

void gui_taskbar_add_window(window_t *win) {
    if (taskbar_button_count >= GUI_MAX_WINDOWS || !win) return;

    taskbar_button_t *btn = &taskbar_buttons[taskbar_button_count++];

    kstrncpy(btn->label, win->title, sizeof(btn->label) - 1);
    btn->label[sizeof(btn->label) - 1] = '\0';

    btn->window = win;
    btn->active = win->focused;
    btn->hovered = false;

    btn->bounds.x = 8 + (taskbar_button_count - 1) * (TASKBAR_BUTTON_WIDTH + 4);
    btn->bounds.y = screen_height - TASKBAR_HEIGHT + 6;
    btn->bounds.w = TASKBAR_BUTTON_WIDTH;
    btn->bounds.h = TASKBAR_BUTTON_HEIGHT;

    gui_taskbar_update_window(win);
}

void gui_taskbar_remove_window(window_t *win) {
    if (!win) return;

    for (u32 i = 0; i < taskbar_button_count; i++) {
        if (taskbar_buttons[i].window == win) {
            for (u32 j = i; j < taskbar_button_count - 1; j++) {
                taskbar_buttons[j] = taskbar_buttons[j + 1];
            }
            taskbar_button_count--;
            break;
        }
    }
}

void gui_taskbar_update_window(window_t *win) {
    if (!win) return;

    for (u32 i = 0; i < taskbar_button_count; i++) {
        if (taskbar_buttons[i].window == win) {
            taskbar_buttons[i].active = win->focused && !win->minimized;
            break;
        }
    }
}

void gui_taskbar_click(s32 x, s32 y) {
    s32 taskbar_y = screen_height - TASKBAR_HEIGHT;
    if (y < taskbar_y) return;

    for (u32 i = 0; i < taskbar_button_count; i++) {
        taskbar_button_t *btn = &taskbar_buttons[i];
        if (gui_point_in_rect(x, y, &btn->bounds)) {
            if (btn->window->minimized) {
                gui_window_restore(btn->window);
            } else if (btn->window->focused) {
                gui_window_minimize(btn->window);
            } else {
                gui_window_focus(btn->window);
            }
            break;
        }
    }
}

/* ============================================================
   КОНТЕКСТНОЕ МЕНЮ
   ============================================================ */

void gui_context_menu_init(context_menu_t *menu) {
    if (!menu) return;
    menu->item_count = 0;
    menu->visible = false;
}

void gui_context_menu_add_item(context_menu_t *menu, const char *label, void (*callback)(void)) {
    if (!menu || menu->item_count >= GUI_MAX_MENU_ITEMS) return;

    menu_item_t *item = &menu->items[menu->item_count++];

    kstrncpy(item->label, label, sizeof(item->label) - 1);
    item->label[sizeof(item->label) - 1] = '\0';
    item->enabled = true;
    item->callback = callback;
}

void gui_context_menu_show(context_menu_t *menu, s32 x, s32 y) {
    if (!menu || menu->item_count == 0) return;

    menu->visible = true;

    s32 menu_width = 160;
    s32 menu_height = menu->item_count * 24 + 4;

    if (x + menu_width > (s32)screen_width) {
        x = screen_width - menu_width - 4;
    }
    if (y + menu_height > (s32)screen_height) {
        y = screen_height - menu_height - 4;
    }

    menu->bounds.x = x;
    menu->bounds.y = y;
    menu->bounds.w = menu_width;
    menu->bounds.h = menu_height;

    context_menu_active = true;
}

void gui_context_menu_hide(context_menu_t *menu) {
    if (!menu) return;
    menu->visible = false;
    context_menu_active = false;
}

void gui_context_menu_render(context_menu_t *menu) {
    if (!menu || !menu->visible) return;

    vesa_rect(menu->bounds.x, menu->bounds.y,
              menu->bounds.w, menu->bounds.h, COLOR_PANEL);

    vesa_rect(menu->bounds.x, menu->bounds.y,
              menu->bounds.w, 1, COLOR_BORDER);
    vesa_rect(menu->bounds.x, menu->bounds.y + menu->bounds.h - 1,
              menu->bounds.w, 1, COLOR_BORDER);
    vesa_rect(menu->bounds.x, menu->bounds.y,
              1, menu->bounds.h, COLOR_BORDER);
    vesa_rect(menu->bounds.x + menu->bounds.w - 1, menu->bounds.y,
              1, menu->bounds.h, COLOR_BORDER);

    for (u32 i = 0; i < menu->item_count; i++) {
        menu_item_t *item = &menu->items[i];
        s32 item_y = menu->bounds.y + 2 + i * 24;

        vesa_rect(menu->bounds.x + 1, item_y,
                  menu->bounds.w - 2, 22, item->enabled ? COLOR_PANEL : COLOR_BG);
    }
}

bool gui_context_menu_handle_click(context_menu_t *menu, s32 x, s32 y) {
    if (!menu || !menu->visible) return false;
    if (!gui_point_in_rect(x, y, &menu->bounds)) return true;

    s32 item_index = (y - menu->bounds.y - 2) / 24;
    if (item_index >= 0 && (u32)item_index < menu->item_count) {
        menu_item_t *item = &menu->items[item_index];
        if (item->enabled && item->callback) {
            item->callback();
            return true;
        }
    }

    return false;
}

/* ============================================================
   МЫШЬ
   ============================================================ */

void gui_mouse_get_state(mouse_state_t *state) {
    if (state) *state = mouse_state;
}

void gui_mouse_set_pos(s32 x, s32 y) {
    mouse_state.pos.x = x;
    mouse_state.pos.y = y;
}

void gui_mouse_render(void) {
    s32 x = mouse_state.pos.x;
    s32 y = mouse_state.pos.y;

    vesa_rect(x - 1, y - 8, 3, 17, COLOR_WHITE);
    vesa_rect(x - 8, y - 1, 17, 3, COLOR_WHITE);
    vesa_put_pixel(x, y, COLOR_DANGER);
}

/* ============================================================
   DRAG & DROP
   ============================================================ */

void gui_drag_start(desktop_icon_t *icon, s32 x, s32 y) {
    if (!icon) return;
    dragged_icon = icon;
    icon->dragging = true;
    drag_start_pos.x = x;
    drag_start_pos.y = y;
}

void gui_drag_move(s32 x, s32 y) {
    if (!dragged_icon) return;

    s32 dx = x - drag_start_pos.x;
    s32 dy = y - drag_start_pos.y;

    dragged_icon->bounds.x += dx;
    dragged_icon->bounds.y += dy;

    drag_start_pos.x = x;
    drag_start_pos.y = y;
}

void gui_drag_end(void) {
    if (!dragged_icon) return;
    dragged_icon->dragging = false;
    dragged_icon = NULL;
}

bool gui_is_dragging(void) {
    return dragged_icon != NULL;
}

desktop_icon_t* gui_get_dragged_icon(void) {
    return dragged_icon;
}

/* ============================================================
   УТИЛИТЫ
   ============================================================ */

void gui_set_focus(window_t *win) {
    gui_window_focus(win);
}

window_t* gui_get_focused_window(void) {
    return focused_window;
}

/* ============================================================
   HIT TESTING
   ============================================================ */

gui_hit_test_t gui_hit_test(s32 x, s32 y) {
    gui_hit_test_t result = {GUI_TARGET_NONE, NULL, x, y};

    if (context_menu_active && gui_point_in_rect(x, y, &active_context_menu.bounds)) {
        result.type = GUI_TARGET_MENU;
        return result;
    }

    for (u32 i = window_count; i > 0; i--) {
        window_t *win = windows[i - 1];
        if (win && win->visible && !win->minimized) {
            if (gui_point_in_rect(x, y, &win->bounds)) {
                if (y < win->bounds.y + 24) {
                    if (x >= win->bounds.x + win->bounds.w - 20 && x < win->bounds.x + win->bounds.w - 4) {
                        result.type = GUI_TARGET_CLOSE_BUTTON;
                        result.object = win;
                        return result;
                    }
                    if (x >= win->bounds.x + win->bounds.w - 40 && x < win->bounds.x + win->bounds.w - 24) {
                        result.type = GUI_TARGET_MIN_BUTTON;
                        result.object = win;
                        return result;
                    }
                }
                result.type = GUI_TARGET_WINDOW;
                result.object = win;
                return result;
            }
        }
    }

    if (y >= (s32)(screen_height - TASKBAR_HEIGHT)) {
        result.type = GUI_TARGET_TASKBAR;
        return result;
    }

    desktop_icon_t *icon = gui_desktop_hit_test(x, y);
    if (icon) {
        result.type = GUI_TARGET_DESKTIC;
        result.object = icon;
        return result;
    }

    return result;
}
