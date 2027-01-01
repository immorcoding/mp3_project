/**
 * @file gui_service_view_reader.c
 * @brief Main 顶层的阅读区域与浮动导航。状态栏沿用原对象。
 */
#include "Service/gui/view/gui_service_view_screens.h"
#include "Service/gui/gui_service_config.h"
#include "Service/gui/main/books/gui_service_books.h"
#include "Service/gui/font/gui_service_font.h"
#include "Service/gui/theme/gui_service_theme_style.h"

/**
 * @brief 创建可单独命中的菜单区域，截获拖动且不向正文冒泡。
 * @param[in] surface 阅读层。
 * @param[in] align 上下对齐。
 * @param[in] height 面板高度。
 * @return 面板对象，生命周期同阅读层。
 */
static lv_obj_t *reader_panel(lv_obj_t *surface, lv_align_t align, lv_coord_t height)
{
    lv_obj_t *panel = lv_obj_create(surface);
    lv_obj_remove_style_all(panel);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(panel, lv_pct(100), height);
    lv_obj_align(panel, align, 0, 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, LV_PART_MAIN);
    service_gui_theme_style_add(panel, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_PANEL, LV_PART_MAIN);
    lv_obj_add_event_cb(panel, service_gui_reader_event, LV_EVENT_ALL, NULL);
    return panel;
}

/**
 * @brief 创建独立命中的菜单操作。使用固件英文字体，不引用会被覆盖的正文解码区。
 * @param[in] parent 菜单或导航。
 * @param[in] x 相对左边的像素。
 * @param[in] width 命中宽度。
 * @param[in] height 命中高度。
 * @param[in] text 动作名。
 * @return 常驻的单行按钮标签。
 */
static lv_obj_t *reader_button(lv_obj_t *parent, lv_coord_t x, lv_coord_t width, lv_coord_t height, const char *text)
{
    lv_obj_t *button = lv_label_create(parent);
    lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_size(button, width, height);
    lv_obj_align(button, LV_ALIGN_BOTTOM_LEFT, x, 0);
    lv_obj_set_style_text_font(button, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_align(button, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_pad_top(button, (height - lv_font_montserrat_14.line_height) / 2, LV_PART_MAIN);
    service_gui_theme_style_add(button, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_LINK, LV_PART_MAIN);
    lv_label_set_text(button, text);
    lv_obj_add_event_cb(button, service_gui_reader_event, LV_EVENT_ALL, NULL);
    return button;
}

/**
 * @brief 创建底部工具行和可展开的字号选择器。上方书名随面板增高而上移，正文不参与布局。
 * @param[in,out] reader 保存常驻控件，供手势和实际选中状态使用。
 */
static void reader_menu(Service_GUI_ViewReaderTypeDef *reader)
{
    lv_obj_t *menu = reader_panel(reader->surface, LV_ALIGN_BOTTOM_MID, SERVICE_GUI_READER_MENU_HEIGHT);
    reader->menu = menu;
    reader->book_title = lv_label_create(menu);
    lv_obj_set_style_text_font(reader->book_title, service_gui_font_track_text(), LV_PART_MAIN);
    service_gui_theme_style_add(reader->book_title, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_PRINT, LV_PART_MAIN);
    lv_label_set_long_mode(reader->book_title, LV_LABEL_LONG_DOT);
    lv_obj_set_size(reader->book_title, 212, service_gui_font_track_text()->line_height);
    lv_obj_set_style_text_align(reader->book_title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(reader->book_title, LV_ALIGN_TOP_MID, 0, 8);

    const lv_coord_t row = SERVICE_GUI_READER_ROW_HEIGHT;
    reader->font = reader_button(menu, 0, 80, row, "");
    reader->night = reader_button(menu, 80, 80, row, "Night");
    reader->done = reader_button(menu, 160, 80, row, "Done");
    lv_obj_t *tools[] = {reader->font, reader->night, reader->done};
    for (unsigned i = 0; i < 3; ++i)
    {
        service_gui_theme_style_add(tools[i], SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_PRINT, LV_PART_MAIN);
        lv_obj_set_style_border_opa(tools[i], LV_OPA_20, LV_PART_MAIN);
        lv_obj_set_style_border_width(tools[i], 1, LV_PART_MAIN);
        lv_obj_set_style_border_side(tools[i], LV_BORDER_SIDE_TOP | (i ? LV_BORDER_SIDE_LEFT : 0), LV_PART_MAIN);
    }
    reader->picker = reader_panel(menu, LV_ALIGN_BOTTOM_MID, row);
    lv_obj_set_y(reader->picker, -row);
    const lv_coord_t width = SERVICE_GUI_WIDTH / SERVICE_GUI_READER_SIZE_COUNT;
    for (unsigned i = 0; i < SERVICE_GUI_READER_SIZE_COUNT; ++i)
    {
        char value[4];
        lv_snprintf(value, sizeof(value), "%u", 14U + i * 2U);
        lv_obj_t *choice = reader_button(reader->picker, i * width + 3, width - 6, row - 4, value);
        lv_obj_set_y(choice, -2);
        lv_obj_set_style_radius(choice, 7, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(choice, LV_OPA_COVER, LV_STATE_CHECKED);
        service_gui_theme_style_add(choice, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_LINK, LV_STATE_CHECKED);
        service_gui_theme_style_add(choice, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_PANEL, LV_STATE_CHECKED);
        reader->sizes[i] = choice;
    }
}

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
    lv_label_set_long_mode(reader->body, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(reader->body, SERVICE_GUI_READER_WIDTH);
    lv_obj_align(reader->body, LV_ALIGN_TOP_MID, 0, SERVICE_GUI_READER_PADDING);
    service_gui_theme_style_add(reader->body, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_PRINT, LV_PART_MAIN);

    reader->heading = lv_label_create(surface);
    lv_obj_add_flag(reader->heading, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(reader->heading, "");
    lv_label_set_long_mode(reader->heading, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(reader->heading, SERVICE_GUI_READER_WIDTH);
    lv_obj_align(reader->heading, LV_ALIGN_TOP_MID, 0, SERVICE_GUI_READER_PADDING);
    lv_obj_set_style_text_align(reader->heading, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    service_gui_theme_style_add(reader->heading, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_PRINT, LV_PART_MAIN);

    reader->notice = lv_label_create(surface);
    lv_obj_set_style_text_font(reader->notice, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_align(reader->notice, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    service_gui_theme_style_add(reader->notice, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_PRINT, LV_PART_MAIN);
    lv_obj_center(reader->notice);

    reader->navigation = reader_panel(surface, LV_ALIGN_TOP_MID, 33);
    reader->back = reader_button(reader->navigation, 0, 80, 33, LV_SYMBOL_LEFT " Books");
    lv_obj_set_style_pad_left(reader->back, 1, LV_PART_MAIN);
    reader_menu(reader);
}
