/*
 * genesisOS — GUI Subsystem
 * Подсистема графического интерфейса пользователя
 * Лицензия: MIT
 */

#pragma once

#include "../../include/genesis/genesis.h"

/* ============================================================
   ОСНОВНЫЕ ТИПЫ И КОНСТАНТЫ
   ============================================================ */

#define GUI_MAX_WINDOWS      16
#define GUI_MAX_ICONS        32
#define GUI_MAX_MENU_ITEMS   16

/* Типы событий */
typedef enum {
    GUI_EVENT_NONE      = 0,
    GUI_EVENT_MOUSE_MOVE,
    GUI_EVENT_MOUSE_DOWN,
    GUI_EVENT_MOUSE_UP,
    GUI_EVENT_KEY_DOWN,
    GUI_EVENT_KEY_UP,
    GUI_EVENT_CLICK,
    GUI_EVENT_DBL_CLICK,
    GUI_EVENT_DRAG_START,
    GUI_EVENT_DRAG_MOVE,
    GUI_EVENT_DRAG_END
} gui_event_type_t;

/* Кнопки мыши */
typedef enum {
    MOUSE_BUTTON_LEFT   = 0,
    MOUSE_BUTTON_RIGHT  = 1,
    MOUSE_BUTTON_MIDDLE = 2
} mouse_button_t;

/* ============================================================
   СТРУКТУРЫ
   ============================================================ */

/* Точка */
typedef struct {
    s32 x;
    s32 y;
} point_t;

/* Прямоугольник */
typedef struct {
    s32 x;
    s32 y;
    s32 w;
    s32 h;
} rect_t;

/* Иконка рабочего стола */
typedef struct {
    char     name[64];
    rect_t   bounds;
    u32      color;
    bool     visible;
    bool     selected;
    bool     dragging;
    char     exec_path[128];   /* Путь к исполняемому файлу */
} desktop_icon_t;

/* Пункт меню */
typedef struct {
    char     label[64];
    bool     enabled;
    void     (*callback)(void);
} menu_item_t;

/* Контекстное меню */
typedef struct {
    rect_t      bounds;
    menu_item_t items[GUI_MAX_MENU_ITEMS];
    u32         item_count;
    bool        visible;
} context_menu_t;

/* Окно */
typedef struct {
    char     title[64];
    rect_t   bounds;
    rect_t   client_area;
    bool     visible;
    bool     focused;
    bool     minimized;
    bool     dragging;
    bool     resizing;
    point_t  drag_offset;
    u32      border_color;
    u32      title_color;
    u32      bg_color;
} window_t;

/* Событие */
typedef struct {
    gui_event_type_t type;
    point_t          pos;
    point_t          prev_pos;
    mouse_button_t   button;
    u32              key_code;
    u32              modifiers;
    void            *target;
} gui_event_t;

/* Мышь */
typedef struct {
    point_t   pos;
    point_t   prev_pos;
    bool      buttons[3];
    bool      clicked;
    bool      dbl_clicked;
    s32       wheel;
} mouse_state_t;

/* ============================================================
   ПРОТОТИПЫ ФУНКЦИЙ
   ============================================================ */

/* Инициализация */
void gui_init(void);
void gui_shutdown(void);

/* Основной цикл */
void gui_update(void);
void gui_render(void);

/* Обработка событий */
void gui_handle_mouse_move(s32 x, s32 y);
void gui_handle_mouse_down(mouse_button_t button, s32 x, s32 y);
void gui_handle_mouse_up(mouse_button_t button, s32 x, s32 y);
void gui_handle_key_down(u32 key_code);
void gui_handle_key_up(u32 key_code);

/* Окна */
window_t* gui_window_create(const char *title, s32 x, s32 y, s32 w, s32 h);
void       gui_window_destroy(window_t *win);
void       gui_window_show(window_t *win);
void       gui_window_hide(window_t *win);
void       gui_window_focus(window_t *win);
void       gui_window_move(window_t *win, s32 x, s32 y);
void       gui_window_resize(window_t *win, s32 w, s32 h);
void       gui_window_minimize(window_t *win);
void       gui_window_restore(window_t *win);
void       gui_window_render(window_t *win);

/* Рабочий стол */
void       gui_desktop_init(void);
void       gui_desktop_render(void);
void       gui_desktop_add_icon(const char *name, const char *exec_path, s32 x, s32 y, u32 color);
desktop_icon_t* gui_desktop_hit_test(s32 x, s32 y);
void       gui_desktop_launch_icon(desktop_icon_t *icon);

/* Иконки */
void       gui_icon_render(desktop_icon_t *icon);
void       gui_icon_set_selected(desktop_icon_t *icon, bool selected);

/* Панель задач */
void       gui_taskbar_init(void);
void       gui_taskbar_render(void);
void       gui_taskbar_add_window(window_t *win);
void       gui_taskbar_remove_window(window_t *win);
void       gui_taskbar_update_window(window_t *win);
void       gui_taskbar_click(s32 x, s32 y);

/* Контекстное меню */
void       gui_context_menu_init(context_menu_t *menu);
void       gui_context_menu_add_item(context_menu_t *menu, const char *label, void (*callback)(void));
void       gui_context_menu_show(context_menu_t *menu, s32 x, s32 y);
void       gui_context_menu_hide(context_menu_t *menu);
void       gui_context_menu_render(context_menu_t *menu);
bool       gui_context_menu_handle_click(context_menu_t *menu, s32 x, s32 y);

/* Мышь */
void       gui_mouse_get_state(mouse_state_t *state);
void       gui_mouse_set_pos(s32 x, s32 y);
void       gui_mouse_render(void);

/* Перетаскивание (Drag & Drop) */
void       gui_drag_start(desktop_icon_t *icon, s32 x, s32 y);
void       gui_drag_move(s32 x, s32 y);
void       gui_drag_end(void);
bool       gui_is_dragging(void);
desktop_icon_t* gui_get_dragged_icon(void);

/* Утилиты */
bool       gui_point_in_rect(s32 x, s32 y, const rect_t *rect);
bool       gui_rects_intersect(const rect_t *a, const rect_t *b);
void       gui_set_focus(window_t *win);
window_t*  gui_get_focused_window(void);

/* Кнопки (для панели задач) */
typedef struct {
    char     label[32];
    window_t *window;
    rect_t   bounds;
    bool     active;
    bool     hovered;
} taskbar_button_t;

#define TASKBAR_HEIGHT 40
#define TASKBAR_BUTTON_WIDTH 120
#define TASKBAR_BUTTON_HEIGHT 28

/* Перечисление для идентификации цели клика */
typedef enum {
    GUI_TARGET_NONE,
    GUI_TARGET_DESKTIC,
    GUI_TARGET_WINDOW,
    GUI_TARGET_TASKBAR,
    GUI_TARGET_MENU,
    GUI_TARGET_CLOSE_BUTTON,
    GUI_TARGET_MIN_BUTTON,
    GUI_TARGET_MAX_BUTTON
} gui_target_t;

/* Результат hit-тестирования */
typedef struct {
    gui_target_t type;
    void         *object;
    s32          x;
    s32          y;
} gui_hit_test_t;

gui_hit_test_t gui_hit_test(s32 x, s32 y);
