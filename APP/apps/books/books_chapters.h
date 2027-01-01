/**
 * @file books_chapters.h
 * @brief 后台顺读后发布只读目录。GUI 在独立窗口判定显式章头，不接触后台可写状态。
 */
#ifndef BOOKS_CHAPTERS_H
#define BOOKS_CHAPTERS_H

#include "APP/apps/books/books_config.h"
#include "APP/apps/books/books_text.h"

typedef struct
{
    uint32_t Start;   /**< 原文行首，含标题缩进，不含文件 BOM。 */
    uint32_t Body;    /**< 章名后原文起点。 */
    char Title[4U * BOOKS_TITLE_GLYPHS + 1U];
    uint8_t Split;    /**< 分行回目原有换行的 UTF-8 位置，目录用空格连接。 */
} Books_ChapterTypeDef;

typedef enum
{
    BOOKS_INDEX_PENDING,
    BOOKS_INDEX_READY,
    BOOKS_INDEX_EMPTY,
    BOOKS_INDEX_ERROR
} Books_IndexStateTypeDef;

typedef struct
{
    Books_IndexStateTypeDef State;
    uint32_t Count;
    const Books_ChapterTypeDef *Entries;
    const uint8_t *Marks;           /**< 与目录同寿命。完整顺读后才能按原文块号访问。 */
    Books_EncodingTypeDef Encoding; /**< 后台顺读确认的编码，用于长 ASCII 前缀后的跳转。 */
} Books_IndexTypeDef;

const Books_ChapterTypeDef *books_chapters_preview(Books_EncodingTypeDef encoding, const uint8_t *src,
                                                  uint32_t *length, uint32_t offset, bool line_start, bool eof);
void books_chapters_begin(uint32_t first, Books_EncodingTypeDef encoding);
Books_IndexTypeDef books_chapters_feed(const uint8_t *src, uint32_t length, bool eof);

#endif /* BOOKS_CHAPTERS_H */
