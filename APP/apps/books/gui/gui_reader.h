/**
 * @file gui_reader.h
 * @brief GUI 任务侧的阅读会话及原文块需求。
 */
#ifndef GUI_READER_H
#define GUI_READER_H

#include "Service/gui/gui_service.h"

void gui_reader_init(void);
void gui_reader_open(uint32_t volume, const char *path, const char *title);
void gui_reader_close(void);
void gui_reader_step(const Service_GUI_InputTypeDef *input);

#endif /* GUI_READER_H */
