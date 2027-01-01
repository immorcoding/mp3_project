/**
 * @file gui_resume.h
 * @brief GUI 单线程的续读和偏好接缝。书架下标指未经展示排序的扫描结果。
 */
#ifndef GUI_RESUME_H
#define GUI_RESUME_H

#include "APP/apps/books/books_app.h"
#include "APP/apps/books/books_resume.h"

void gui_resume_init(const Books_ShelfTypeDef *shelf);
void gui_resume_reset(void);
void gui_resume_warn(const char *message);
void gui_resume_select(uint16_t index);
void gui_resume_exit(void);
bool gui_resume_step(void);
const Books_PositionTypeDef *gui_resume_saved(uint16_t shelf_index);
void gui_resume_idle(bool visible);
void gui_resume_interrupt(void);
void gui_resume_visible(uint64_t offset, uint64_t size, Books_EncodingTypeDef encoding, uint64_t rewind,
                        uint16_t progress, const char *chapter);
void gui_resume_moved(void);
bool gui_resume_anchor(uint64_t actual_size, uint64_t *offset, Books_EncodingTypeDef *encoding,
                       uint64_t *rewind);
bool gui_resume_position(uint16_t shelf_index, uint64_t *offset, uint64_t *size, uint64_t *order);
bool gui_resume_preferences(uint8_t *pixels, bool *night);
void gui_resume_set_preferences(uint8_t pixels, bool night, uint8_t changed);

#endif /* GUI_RESUME_H */
