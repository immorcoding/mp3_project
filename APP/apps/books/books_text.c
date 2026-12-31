/**
 * @file books_text.c
 * @brief 有界解码一个原文字符，字节边界不依赖分块位置。
 */
#include "APP/apps/books/books_text.h"
#include "APP/apps/books/books_config.h"
#include "Service/filesystem/filesystem_text.h"

#include <string.h>

static const Books_CharTypeDef invalid = {'?', 1U, 1U, {'?'}};

/**
 * @brief 解码 UTF-8 多字节字符，拒绝代理项和超长编码。
 * @param[in] src 至少有一个字节的非 ASCII 原文。
 * @param[in] length 本块剩余字节数。
 * @param[in] eof 此块是否包含文件结尾。
 * @return 原文消耗量与显示字符，缺数据时不消耗。
 */
static Books_CharTypeDef decode_utf8(const uint8_t *src, uint32_t length, bool eof)
{
    uint8_t lead = src[0];
    if ((lead < 0xC2U) || (lead > 0xF4U))
    {
        return invalid;
    }
    uint8_t width = lead < 0xE0U ? 2U : (lead < 0xF0U ? 3U : 4U);
    uint32_t cp = lead & (0x7FU >> width);
    for (uint8_t i = 1U; i < width; ++i)
    {
        if (i == length)
        {
            return eof ? invalid : (Books_CharTypeDef){0};
        }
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

/**
 * @brief 查询 CP936 映射，并编码成显示用 UTF-8。
 * @param[in] src 至少有一个字节的非 ASCII 原文。
 * @param[in] length 本块剩余字节数。
 * @param[in] eof 此块是否包含文件结尾。
 * @return 成功消耗两个原文字节，非法时只消耗首字节，保留可能的下一字符。
 */
static Books_CharTypeDef decode_gbk(const uint8_t *src, uint32_t length, bool eof)
{
    if ((src[0] < 0x81U) || (src[0] > 0xFEU))
    {
        return invalid;
    }
    if (length == 1U)
    {
        return eof ? invalid : (Books_CharTypeDef){0};
    }
    if ((src[1] < 0x40U) || (src[1] == 0x7FU) || (src[1] > 0xFEU))
    {
        return invalid;
    }
    uint16_t cp = Service_Filesystem_GbkToUnicode((uint16_t)(((uint16_t)src[0] << 8U) | src[1]));
    if (cp == 0U)
    {
        return invalid;
    }
    if (cp < 0x800U)
    {
        return (Books_CharTypeDef){cp, 2U, 2U,
                                   {(char)(0xC0U | (cp >> 6U)), (char)(0x80U | (cp & 0x3FU))}};
    }
    return (Books_CharTypeDef){cp, 2U, 3U,
                               {(char)(0xE0U | (cp >> 12U)), (char)(0x80U | ((cp >> 6U) & 0x3FU)),
                                (char)(0x80U | (cp & 0x3FU))}};
}

/**
 * @brief 从可信的字符边界解码一字，原文与显示长度分别计量。
 * @param[in] encoding 会话选择的编码。未知时按 UTF-8 解释。
 * @param[in] src 原文字节。
 * @param[in] length 本块剩余字节数。
 * @param[in] eof 此块是否包含文件结尾。
 * @return CRLF 归一为 LF，缺数据时不消耗，坏字节单独显示问号。
 */
Books_CharTypeDef books_decode(Books_EncodingTypeDef encoding, const uint8_t *src, uint32_t length, bool eof)
{
    if (length == 0U)
    {
        return (Books_CharTypeDef){0};
    }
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
    if (lead < 0x80U)
    {
        return lead == 0U ? invalid : (Books_CharTypeDef){lead, 1U, 1U, {(char)lead}};
    }
    return encoding == BOOKS_ENCODING_GBK ? decode_gbk(src, length, eof) : decode_utf8(src, length, eof);
}

/**
 * @brief 统计定长样本在一种编码下可确认的坏字节，排除样本边上的未完字符。
 * @param[in] encoding 待比较的编码。
 * @param[in] src 首个有歧义字节。
 * @param[in] length 样本长度。
 * @param[in] eof 样本是否到达真正的文件结尾。
 * @return 必须逐字节替换的非 ASCII 字节数。
 */
static uint32_t probe_errors(Books_EncodingTypeDef encoding, const uint8_t *src, uint32_t length, bool eof)
{
    uint32_t errors = 0U;
    for (uint32_t pos = 0U; pos < length;)
    {
        Books_CharTypeDef ch = books_decode(encoding, src + pos, length - pos, eof);
        if (ch.Bytes == 0U)
        {
            break;
        }
        errors += (ch.Bytes == 1U) && (src[pos] >= 0x80U);
        pos += ch.Bytes;
    }
    return errors;
}

/**
 * @brief 探测首段非 ASCII；ASCII 和两者都非法的字节可先按共通结果显示。
 * @param[in] src 首次顺读的未检测区起始位置，BOM 已单独处理。
 * @param[in] length 可检查的字节数。
 * @param[in] eof 该段是否结束于文件末尾。
 * @param[out] shared 两种解码的公共原文前缀长度，可在编码未定时先消费。
 * @return 未区分且尚未到文件结尾时返回 UNKNOWN；首次有明确证据时锁定，歧义优先 UTF-8。
 */
Books_EncodingTypeDef books_probe_encoding(const uint8_t *src, uint32_t length, bool eof, uint32_t *shared)
{
    *shared = 0U;
    while (*shared < length)
    {
        if (src[*shared] >= 0x80U)
        {
            const uint8_t *start = src + *shared;
            uint32_t left = length - *shared;
            Books_CharTypeDef utf8 = decode_utf8(start, left, eof);
            if (utf8.Bytes == 0U)
            {
                return BOOKS_ENCODING_UNKNOWN;
            }
            if (utf8.Bytes >= 3U)
            {
                return BOOKS_ENCODING_UTF8;
            }
            Books_CharTypeDef gbk = decode_gbk(start, left, eof);
            if (gbk.Bytes == 0U)
            {
                return BOOKS_ENCODING_UNKNOWN;
            }
            if (gbk.Bytes == 2U)
            {
                if (utf8.Bytes == 1U)
                {
                    return BOOKS_ENCODING_GBK;
                }
                /* 同一对字节可同时编码成两个不同字符，按有限样本的坏字节数择优。 */
                if ((left < BOOKS_ENCODING_PROBE_BYTES) && !eof)
                {
                    return BOOKS_ENCODING_UNKNOWN;
                }
                uint32_t sample = left < BOOKS_ENCODING_PROBE_BYTES ? left : BOOKS_ENCODING_PROBE_BYTES;
                bool last = eof && (sample == left);
                return probe_errors(BOOKS_ENCODING_GBK, start, sample, last) <
                       probe_errors(BOOKS_ENCODING_UTF8, start, sample, last) ? BOOKS_ENCODING_GBK : BOOKS_ENCODING_UTF8;
            }
            if (utf8.Bytes == 2U)
            {
                return BOOKS_ENCODING_UTF8;
            }
        }
        ++*shared;
    }
    return eof ? BOOKS_ENCODING_UTF8 : BOOKS_ENCODING_UNKNOWN;
}

/**
 * @brief 从可信起点向前对齐原文落点，避免把 GBK 尾字节或 CRLF 的 LF 当作起点。
 * @param[in] encoding 会话编码。
 * @param[in] src 从可信字符起点开始的连续原文。
 * @param[in] length 可检查的原文字节数。
 * @param[in] offset 目标位置，相对 src 的字节数。
 * @param[in] eof 此块是否包含文件结尾。
 * @return 不超过目标的最后一个已确认边界，相对 src 的字节数。
 */
uint32_t books_boundary(Books_EncodingTypeDef encoding, const uint8_t *src, uint32_t length, uint32_t offset, bool eof)
{
    uint32_t pos = 0U;
    while ((pos < offset) && (pos < length))
    {
        Books_CharTypeDef ch = books_decode(encoding, src + pos, length - pos, eof);
        if ((ch.Bytes == 0U) || (ch.Bytes > offset - pos))
        {
            break;
        }
        pos += ch.Bytes;
    }
    return pos;
}
