/**
 * @file gui_books.h
 * @brief Books 的 GUI 任务入口。
 */
#ifndef GUI_BOOKS_H
#define GUI_BOOKS_H

#include "Service/gui/gui_service.h"

void gui_books_init(void);
void gui_books_step(const Service_GUI_InputTypeDef *input);

#endif /* GUI_BOOKS_H */
