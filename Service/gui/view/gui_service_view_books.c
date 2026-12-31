/**
 * @file gui_service_view_books.c
 * @brief Books 手写内容页，复用 Main 的状态栏、壁纸和分页容器。
 */
#include "Service/gui/view/gui_service_view_screens.h"
#include "Service/gui/gui_service_config.h"
#include "Service/gui/font/gui_service_font.h"
#include "Service/gui/theme/gui_service_theme_style.h"
#include "Service/gui/main/books/gui_service_books.h"

/**
 * @brief 创建不截获手势的主题文字。
 * @param[in] parent 父对象。
 * @param[in] font 常驻字体。
 * @param[in] text 初始文本。
 * @return 随父对象存活的标签。
 */
static lv_obj_t *books_label(lv_obj_t *parent, const lv_font_t *font, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_remove_style_all(label);
    lv_obj_clear_flag(label, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    service_gui_theme_style_add(label, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_INK, LV_PART_MAIN);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(label, text);
    return label;
}

/**
 * @brief 建立三列中的一个书名控件。封面与目录名分开，目录名随书架一同纵向滚动。
 * @param[out] books 本页控件集合。
 * @param[in] index 架内位置。
 */
static void books_create_item(Service_GUI_ViewBooksTypeDef *books, uint16_t index)
{
    lv_coord_t x = 13 + (index % SERVICE_GUI_BOOKS_COLUMNS) * SERVICE_GUI_BOOKS_PITCH_X;
    lv_coord_t y = 3 + (index / SERVICE_GUI_BOOKS_COLUMNS) * SERVICE_GUI_BOOKS_PITCH_Y;
    lv_obj_t *cover = lv_obj_create(books->grid);
    lv_obj_remove_style_all(cover);
    lv_obj_set_size(cover, SERVICE_GUI_BOOKS_WIDTH, SERVICE_GUI_BOOKS_HEIGHT);
    lv_obj_set_pos(cover, x, y);
    lv_obj_clear_flag(cover, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(cover, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_radius(cover, 4, LV_PART_MAIN);
    service_gui_theme_style_add(cover, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_WASH, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(cover, 34, LV_PART_MAIN);
    service_gui_theme_style_add(cover, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_ACCENT, LV_PART_MAIN);
    lv_obj_set_style_border_side(cover, LV_BORDER_SIDE_LEFT, LV_PART_MAIN);
    lv_obj_set_style_border_width(cover, 3, LV_PART_MAIN);
    service_gui_theme_style_add(cover, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_ACCENT, LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(cover, 85, LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(cover, 65, LV_STATE_PRESSED);
    lv_obj_add_event_cb(cover, service_gui_books_click, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)index);

    const lv_font_t *font = service_gui_font_track_text();
    lv_obj_t *title = books_label(cover, font, "");
    lv_obj_set_size(title, 54, lv_font_get_line_height(font) * 3);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 12);

    lv_obj_t *caption = books_label(books->grid, font, "");
    lv_obj_set_size(caption, SERVICE_GUI_BOOKS_WIDTH, lv_font_get_line_height(font));
    lv_label_set_long_mode(caption, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(caption, x, y + SERVICE_GUI_BOOKS_HEIGHT + 1);
    lv_obj_set_style_text_opa(caption, 185, LV_PART_MAIN);
    service_gui_theme_style_add(caption, SERVICE_GUI_THEME_TEXT, SERVICE_GUI_THEME_ACCENT, LV_STATE_CHECKED);
    lv_obj_set_style_text_opa(caption, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_add_flag(caption, LV_OBJ_FLAG_HIDDEN);

    books->cover[index] = cover;
    books->title[index] = title;
    books->caption[index] = caption;
}

/**
 * @brief 创建固定标题和可纵滑书架，横滑仍由 Main 处理，整个产品周期内复用控件。
 * @param[out] view Main 的句柄集合。
 * @param[in] page Books 既有透明页。
 */
void service_gui_view_books_create(Service_GUI_ViewTypeDef *view, lv_obj_t *page)
{
    Service_GUI_ViewBooksTypeDef *books = &view->books;
    lv_obj_t *heading = books_label(page, &lv_font_montserrat_16, "Books");
    lv_obj_align(heading, LV_ALIGN_TOP_LEFT, 12, 4);
    books->summary = books_label(page, &lv_font_montserrat_12, "");
    lv_obj_align(books->summary, LV_ALIGN_TOP_RIGHT, -12, 7);
    books->message = books_label(page, &lv_font_montserrat_12, "");
    lv_obj_set_style_text_line_space(books->message, 7, LV_PART_MAIN);
    lv_obj_center(books->message);

    books->grid = lv_obj_create(page);
    lv_obj_remove_style_all(books->grid);
    lv_obj_set_size(books->grid, lv_pct(100), 238);
    lv_obj_align(books->grid, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_scroll_dir(books->grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(books->grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(books->grid, LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    for (uint16_t i = 0U; i < SERVICE_GUI_BOOKS_MAX; ++i)
    {
        books_create_item(books, i);
    }
}
