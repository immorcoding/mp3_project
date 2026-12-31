/**
 * @file books_text.h
 * @brief 原文字符到显示码点和 UTF-8 的转换。
 */
#ifndef BOOKS_TEXT_H
#define BOOKS_TEXT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint32_t Codepoint;
    uint8_t Bytes;    /**< 消耗原文字节数，零表示需要续读。 */
    uint8_t Length;   /**< 显示字节数，独立于原文。 */
    char Text[4];
} Books_CharTypeDef;

Books_CharTypeDef books_decode(const uint8_t *src, uint32_t length, bool eof);

#endif /* BOOKS_TEXT_H */
