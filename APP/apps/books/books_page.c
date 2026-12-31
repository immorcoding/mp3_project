/**
 * @file books_page.c
 * @brief 按真实字形前进量和可用行数分页，原文定位独立于显示串。
 */
#include "APP/apps/books/books_page.h"

#include <string.h>

typedef struct
{
    uint16_t Bytes;
    uint16_t Length;
    bool Visible;
} Books_LineTypeDef;

/**
 * @brief 中文与英文常用句末符号尽量不单独起行。
 * @param[in] cp 待放在新行开头的码点。
 * @return 为真时优先选择更早的断点。
 */
static bool closing(uint32_t cp)
{
    switch (cp)
    {
        case ',': case '.': case ':': case ';': case '?': case '!': case ')': case ']':
        case 0x3001: case 0x3002: case 0x300B: case 0x300D: case 0x300F: case 0x3011:
        case 0xFF0C: case 0xFF01: case 0xFF09: case 0xFF1A: case 0xFF1B: case 0xFF1F:
        case 0x2019: case 0x201D: case 0x2026:
            return true;
        default:
            return false;
    }
}

/**
 * @brief 暂写一行。逐字符记录合法断点，末字以无后继计宽，行内才计入字偶距。
 * @param[out] text 至少可容纳 BOOKS_LINE_GLYPHS 个完整字符的临时区。
 * @param[in] metrics 当前阅读字号的度量。
 * @param[in] encoding 当前阅读会话的编码。
 * @param[in] src 本行原文首字节。
 * @param[in] length 可用原文字节。
 * @param[in] eof 本块是否抵达文件末尾。
 * @return 断点的原文与显示长度，原文长度为零表示本行尚需续读。
 */
static Books_LineTypeDef measure_line(char *text, const Service_GUI_ReaderMetricsTypeDef *metrics,
                                     Books_EncodingTypeDef encoding, const uint8_t *src, uint32_t length, bool eof)
{
    Books_LineTypeDef line = {0};
    Books_LineTypeDef legal = {0};
    uint32_t width = 0U;
    uint32_t prev = 0U;
    for (uint32_t i = 0U; i < BOOKS_LINE_GLYPHS; ++i)
    {
        if (line.Bytes == length)
        {
            return eof ? line : (Books_LineTypeDef){0};
        }
        Books_CharTypeDef ch = books_decode(encoding, src + line.Bytes, length - line.Bytes, eof);
        if (ch.Bytes == 0U)
        {
            return (Books_LineTypeDef){0};
        }
        if (ch.Codepoint == '\n')
        {
            line.Bytes += ch.Bytes;
            break;
        }
        if (i != 0U)
        {
            if (!closing(ch.Codepoint))
            {
                legal = line;
            }
            width += metrics->Advance(prev, ch.Codepoint);
            if (width + metrics->Advance(ch.Codepoint, 0U) > metrics->Width)
            {
                return legal.Bytes != 0U ? legal : line;
            }
        }
        prev = ch.Codepoint;
        memcpy(text + line.Length, ch.Text, ch.Length);
        line.Length += ch.Length;
        line.Bytes += ch.Bytes;
        line.Visible |= (prev != ' ') && (prev != '\t');
    }
    return line;
}

/**
 * @brief 只提交完整行，行尾跨块时由调用方保留从 End 开始的原文。满页即交付，不预读下页空行。
 * @param[in,out] page 初始化为零并设置会话编码，把 Start、End 设为同一原文位置。成功后 Text 以零结尾。
 * @param[in] metrics 当前度量，行数和行宽均为正。
 * @param[in] src 从页内 End 开始的连续原文。
 * @param[in] length 可用字节。
 * @param[in] eof 本块是否抵达文件末尾。
 * @return 页满或文件结束返回真，否则调用者拼接下一块继续。
 */
bool books_page_feed(Books_PageTypeDef *page, const Service_GUI_ReaderMetricsTypeDef *metrics,
                     const uint8_t *src, uint32_t length, bool eof)
{
    while ((length != 0U) && (page->Rows < metrics->Rows))
    {
        uint16_t gap = page->Rows == 0U ? 0U : (page->Blank && (page->Rows + 1U < metrics->Rows) ? 2U : 1U);
        if (page->Length + gap + 4U * BOOKS_LINE_GLYPHS >= sizeof(page->Text))
        {
            return true;
        }
        char *tail = page->Text + page->Length;
        Books_LineTypeDef line = measure_line(tail + gap, metrics, page->Encoding, src, length, eof);
        if (line.Bytes == 0U)
        {
            return false;
        }
        if (line.Visible)
        {
            memset(tail, '\n', gap);
            page->Rows += gap == 0U ? 1U : gap;
            page->Length += gap + line.Length;
        }
        page->Blank = !line.Visible;
        page->Text[page->Length] = 0;
        page->End += line.Bytes;
        src += line.Bytes;
        length -= line.Bytes;
    }
    return eof || (page->Rows == metrics->Rows);
}
