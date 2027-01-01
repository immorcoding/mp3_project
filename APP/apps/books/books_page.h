/**
 * @file books_page.h
 * @brief GUI 任务分页时保留的原文范围与已完成行。
 */
#ifndef BOOKS_PAGE_H
#define BOOKS_PAGE_H

#include "APP/apps/books/books_config.h"
#include "APP/apps/books/books_text.h"
#include "Service/gui/gui_service.h"

typedef struct
{
    uint64_t Start;   /**< 页首原文字节。 */
    uint64_t End;     /**< 已排范围的开后界，下一次传入的数据须从此开始。 */
    Books_EncodingTypeDef Encoding;
    uint16_t Rows;
    uint16_t Length;
    bool Blank;
    char Text[BOOKS_PAGE_BYTES];
} Books_PageTypeDef;

bool books_page_feed(Books_PageTypeDef *page, const Service_GUI_ReaderMetricsTypeDef *metrics,
                     const uint8_t *src, uint32_t length, bool eof);

#endif /* BOOKS_PAGE_H */
