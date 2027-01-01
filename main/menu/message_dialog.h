#pragma once

#include "bsp/input.h"
#include "gamepad_ui.h"
#include "gui_element_icontext.h"
#include "gui_style.h"
#include "pax_types.h"

typedef enum {
    MSG_DIALOG_RETURN_OK,
    MSG_DIALOG_RETURN_NO,
    MSG_DIALOG_RETURN_CANCEL,
} message_dialog_return_type_t;

void render_base_screen_statusbar(pax_buf_t* buffer, gui_theme_t* theme, bool background, bool header, bool footer,
                                  gui_element_icontext_t* header_left, size_t header_left_count,
                                  gui_element_icontext_t* footer_left, size_t footer_left_count,
                                  gui_element_icontext_t* footer_right, size_t footer_right_count);

// Show how full AppFS is in the header (on screens that install or start apps)
void statusbar_show_appfs(bool show);
void message_dialog(pax_buf_t* icon, const char* title, const char* message, const char* action_text);
void busy_dialog(pax_buf_t* icon, const char* title, const char* message, bool header);
void progress_dialog(pax_buf_t* icon, const char* title, const char* message, uint8_t progress, bool header);
void startup_dialog(const char* message);
void reinit_startup_dialog(void);

bsp_input_navigation_key_t adv_dialog(pax_buf_t* icon, const char* title, const char* message,
                                      gui_element_icontext_t* headers, int header_count);

message_dialog_return_type_t adv_dialog_ok(pax_buf_t* icon, const char* title, const char* message);
message_dialog_return_type_t adv_dialog_yes_no(pax_buf_t* icon, const char* title, const char* message);
message_dialog_return_type_t adv_dialog_yes_no_cancel(pax_buf_t* icon, const char* title, const char* message);

#if defined(GAMEPAD_UI)
#define ADV_DIALOG_FOOTER_OK     ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_A " OK"}}), 1
#define ADV_DIALOG_FOOTER_GOBACK ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Back"}}), 1
#define ADV_DIALOG_FOOTER_YES_NO \
    ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_A " Yes"}, {NULL, MCH2022_SYM_B " No"}}), 2
#define ADV_DIALOG_FOOTER_YES_NO_CANCEL                                                                  \
    ((gui_element_icontext_t[]){                                                                         \
        {NULL, MCH2022_SYM_A " Yes"}, {NULL, MCH2022_SYM_B " No"}, {NULL, MCH2022_SYM_MENU " Cancel"}}), \
        3
#define ADV_DIALOG_FOOTER_OK_TEXT(...) ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_A " "}, {NULL, __VA_ARGS__}}), 2
#else
#define ADV_DIALOG_FOOTER_OK ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "OK"}}), 2
#define ADV_DIALOG_FOOTER_GOBACK \
    ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Go back"}}), 2
#define ADV_DIALOG_FOOTER_YES_NO \
    ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "No"}, {get_icon(ICON_F4), "Yes"}}), 3
#define ADV_DIALOG_FOOTER_YES_NO_CANCEL                          \
    ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"},       \
                                {get_icon(ICON_F1), "No"},       \
                                {get_icon(ICON_F4), "Yes"},      \
                                {get_icon(ICON_F6), "Cancel"}}), \
        4
#define ADV_DIALOG_FOOTER_OK_TEXT(...) \
    ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), __VA_ARGS__}}), 2
#endif
