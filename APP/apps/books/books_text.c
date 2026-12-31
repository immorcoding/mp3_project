/**
 * @file books_text.c
 * @brief 有界解码一个原文字符，字节边界不依赖分块位置。
 */
#include "APP/apps/books/books_text.h"

#include <string.h>

/**
 * @brief 从已知字符边界解码 UTF-8，坏字节逐个替换，保留待续的字符和 CR。
 * @param[in] src 至少有一个字节的原文。
 * @param[in] length 本块剩余字节数。
 * @param[in] eof 此块是否包含文件结尾。
 * @return 原文消耗量与显示字符，换行统一为一个 LF，缺数据时不消耗。
 */
Books_CharTypeDef books_decode(const uint8_t *src, uint32_t length, bool eof)
{
    const Books_CharTypeDef invalid = {'?', 1U, 1U, {'?'}};
    uint8_t lead = src[0];
    if (lead == '\r')
    {
        if ((length == 1U) && !eof)
        {
            return (Books_CharTypeDef){0};
        }
        uint8_t bytes = ((length > 1U) && (src[1] == '\n')) ? 2U : 1U;
        return (Books_CharTypeDef){'\n', bytes, 1U, {'\n'}};
    }
    if ((lead == 0U) || ((lead >= 0x80U) && (lead < 0xC2U)) || (lead > 0xF4U))
    {
        return invalid;
    }
    uint8_t width = lead < 0x80U ? 1U : (lead < 0xE0U ? 2U : (lead < 0xF0U ? 3U : 4U));
    if (width > length)
    {
        return eof ? invalid : (Books_CharTypeDef){0};
    }
    uint32_t cp = width == 1U ? lead : lead & (0x7FU >> width);
    for (uint8_t i = 1U; i < width; ++i)
    {
        uint8_t b = src[i];
        if (((b & 0xC0U) != 0x80U) || ((i == 1U) &&
            (((lead == 0xE0U) && (b < 0xA0U)) || ((lead == 0xEDU) && (b >= 0xA0U)) ||
             ((lead == 0xF0U) && (b < 0x90U)) || ((lead == 0xF4U) && (b >= 0x90U)))))
        {
            return invalid;
        }
        cp = (cp << 6) | (b & 0x3FU);
    }
    Books_CharTypeDef result = {cp, width, width, {0}};
    memcpy(result.Text, src, width);
    return result;
}
