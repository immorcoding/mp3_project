/**
 * @file books_index.h
 * @brief 章节索引的 GUI 需求、前台空闲顺读与后台消费边界。
 */
#ifndef BOOKS_INDEX_H
#define BOOKS_INDEX_H

#include "APP/apps/books/books_app.h"
#include "APP/apps/books/books_chapters.h"

void books_index_boot(void);
bool books_index_start(const Books_SelectionTypeDef *book, uint64_t first, uint64_t size,
                       Books_EncodingTypeDef encoding);
bool books_index_receive(const Books_SelectionTypeDef *book, Books_IndexTypeDef *index, uint32_t *seen);
uint32_t books_prefetch_step(const Books_SelectionTypeDef *book);
bool books_prefetch_close(void);
void books_index_step(uint32_t volume);

#endif /* BOOKS_INDEX_H */
