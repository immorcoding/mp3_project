/**
 * @file gui_service_books.c
 * @brief Books 页的显示、输入和选中状态，仅由 GUI 任务访问。
 */
#include "Service/gui/main/books/gui_service_books.h"
#include "Service/gui/gui_service_input.h"
#include "Service/gui/font/gui_service_font.h"
#include "Service/gui/view/gui_service_view.h"

static uint16_t visible_count;

/**
 * @brief LVGL 确认非拖动短按后投递当前书架下标，由下一圈 GUI 任务关联路径。
 * @param[in] event 书名按钮的短按事件。
 */
void service_gui_books_click(lv_event_t *event)
{
    uint16_t index = (uint16_t)(uintptr_t)lv_event_get_user_data(event);
    if (index < visible_count)
    {
        service_gui_input_post(SERVICE_GUI_INPUT_BOOK_SELECT, index);
    }
}

/**
 * @brief 同步应用整架显示数据。换卡取消原有命中，滚回顶部，LVGL 拷贝文字。
 * @param[in] items 显示项，空架可为 NULL。
 * @param[in] count 书籍数量。
 * @param[in] summary 标题行右侧计数或超额提示。
 * @param[in] message 空状态、错误或扫描中提示，有书时传空字符串。
 * @return OK、控件未创建或输入无效。
 */
Service_StatusTypeDef Service_GUI_BooksApply(const Service_GUI_BookTypeDef *items,
                                            uint16_t count, const char *summary, const char *message)
{
    const Service_GUI_ViewBooksTypeDef *books = &service_gui_view_get()->books;
    if (books->grid == NULL)
    {
        return SERVICE_NOT_READY;
    }
    if ((summary == NULL) || (message == NULL) || (count > SERVICE_GUI_BOOKS_MAX) ||
        ((count != 0U) && (items == NULL)))
    {
        return SERVICE_INVALID_PARAM;
    }
    for (uint16_t i = 0U; i < count; ++i)
    {
        if ((items[i].Title == NULL) || (items[i].Folder == NULL))
        {
            return SERVICE_INVALID_PARAM;
        }
    }
    lv_label_set_text(books->summary, summary);
    lv_label_set_text(books->message, message);
    for (uint16_t i = 0U; (i < visible_count) || (i < count); ++i)
    {
        if (lv_obj_has_state(books->cover[i], LV_STATE_PRESSED))
        {
            lv_indev_reset(NULL, books->cover[i]);
        }
        lv_obj_clear_state(books->cover[i], LV_STATE_CHECKED | LV_STATE_PRESSED);
        lv_obj_clear_state(books->caption[i], LV_STATE_CHECKED);
        if (i < count)
        {
            lv_label_set_text(books->title[i], items[i].Title);
            lv_label_set_text(books->caption[i], items[i].Folder);
            lv_obj_clear_flag(books->cover[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(books->caption[i], LV_OBJ_FLAG_HIDDEN);
        }
        else
        {
            lv_obj_add_flag(books->cover[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(books->caption[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    visible_count = count;
    lv_obj_scroll_to_y(books->grid, 0, LV_ANIM_OFF);
    return SERVICE_OK;
}

/**
 * @brief 只对本次前台确认的书着色，失败时在该书下显示错误。
 * @param[in] index 在当前书架的位置。
 * @param[in] available 本次查询是否找到该文件。
 * @param[in] caption 选中后恢复的原说明，允许读取失败后再次选书。
 * @return OK 或参数无效。
 */
Service_StatusTypeDef Service_GUI_BookSelect(uint16_t index, bool available, const char *caption)
{
    const Service_GUI_ViewBooksTypeDef *books = &service_gui_view_get()->books;
    if ((index >= visible_count) || (caption == NULL))
    {
        return SERVICE_INVALID_PARAM;
    }
    for (uint16_t i = 0U; i < visible_count; ++i)
    {
        lv_obj_clear_state(books->cover[i], LV_STATE_CHECKED);
        lv_obj_clear_state(books->caption[i], LV_STATE_CHECKED);
    }
    /* 完整阅读页接入前的板测入口：前四次成功选书各验一档，书架始终使用独立的曲名字体。 */
    static const uint8_t probes[] = {16U, 18U, 20U, 14U};
    static unsigned next_probe;
    if (available && (next_probe < sizeof(probes)))
    {
        (void)service_gui_font_reader_select(probes[next_probe++], NULL, NULL);
    }
    if (available && (service_gui_font_reader() == NULL))
    {
        caption = "No font";
    }
    lv_label_set_text(books->caption[index], available ? caption : "Read error");
    if (available)
    {
        lv_obj_add_state(books->cover[index], LV_STATE_CHECKED);
    }
    lv_obj_add_state(books->caption[index], LV_STATE_CHECKED);
    return SERVICE_OK;
}
