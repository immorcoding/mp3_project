/**
 * @file gui_service_view_reader.c
 * @brief Main 顶层的阅读区域与浮动导航。状态栏沿用原对象。
 */
#include "Service/gui/view/gui_service_view_screens.h"
#include "Service/gui/gui_service_config.h"
#include "Service/gui/main/books/gui_service_books.h"
#include "Service/gui/theme/gui_service_theme_style.h"

/**
 * @brief 创建常驻于 Main 的阅读层。与横滑视口平级，触摸不会交给书架或分页器。
 * @param[out] view Main 已创建，填入阅读控件句柄。
 */
void service_gui_view_reader_create(Service_GUI_ViewTypeDef *view)
{
    Service_GUI_ViewReaderTypeDef *reader = &view->reader;
    lv_obj_t *surface = lv_obj_create(view->main.screen);
    reader->surface = surface;
    lv_obj_remove_style_all(surface);
    lv_obj_set_size(surface, lv_pct(100), SERVICE_GUI_READER_HEIGHT);
    lv_obj_align(surface, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(surface, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(surface, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(surface, LV_OPA_COVER, LV_PART_MAIN);
    service_gui_theme_style_add(surface, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_PAPER, LV_PART_MAIN);
    service_gui_theme_style_add(surface, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_PRINT, LV_PART_MAIN);
    lv_obj_add_event_cb(surface, service_gui_reader_event, LV_EVENT_ALL, NULL);

    reader->body = lv_label_create(surface);
    lv_label_set_text(reader->body, "");
    lv_obj_set_width(reader->body, SERVICE_GUI_READER_WIDTH);
    lv_obj_align(reader->body, LV_ALIGN_TOP_MID, 0, SERVICE_GUI_READER_PADDING);
    lv_obj_set_style_text_line_space(reader->body, SERVICE_GUI_READER_LINE_GAP, LV_PART_MAIN);
    service_gui_theme_style_add(reader->body, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_PRINT, LV_PART_MAIN);

    reader->notice = lv_label_create(surface);
    lv_obj_set_style_text_font(reader->notice, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_align(reader->notice, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    service_gui_theme_style_add(reader->notice, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_PRINT, LV_PART_MAIN);
    lv_obj_center(reader->notice);

    lv_obj_t *nav = lv_obj_create(surface);
    reader->navigation = nav;
    lv_obj_remove_style_all(nav);
    lv_obj_clear_flag(nav, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(nav, lv_pct(100), 33);
    lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, LV_PART_MAIN);
    service_gui_theme_style_add(nav, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_PANEL, LV_PART_MAIN);

    reader->back = lv_obj_create(nav);
    lv_obj_remove_style_all(reader->back);
    lv_obj_clear_flag(reader->back, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(reader->back, 80, 33);
    lv_obj_add_event_cb(reader->back, service_gui_reader_event, LV_EVENT_ALL, NULL);
    lv_obj_t *label = lv_label_create(reader->back);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_14, LV_PART_MAIN);
    service_gui_theme_style_add(label, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_LINK, LV_PART_MAIN);
    lv_label_set_text(label, LV_SYMBOL_LEFT " Books");
    lv_obj_center(label);
}
