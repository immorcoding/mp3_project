/**
 * @file gui_service_books.h
 * @brief 书架与阅读层控件交互，只在 GUI 任务内投递输入。
 */
#ifndef GUI_SERVICE_BOOKS_H
#define GUI_SERVICE_BOOKS_H

#include "lvgl.h"

void service_gui_reader_event(lv_event_t *event);
void service_gui_books_event(lv_event_t *event);
void service_gui_book_cover_apply(lv_obj_t *cover, uint16_t index, const char *title);
void service_gui_book_cover_draw(lv_event_t *event, uint16_t index);

#endif /* GUI_SERVICE_BOOKS_H */
