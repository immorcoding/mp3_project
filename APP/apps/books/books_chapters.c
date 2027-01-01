/**
 * @file books_chapters.c
 * @brief 独立短行识别。原文偏移与 UTF-8 章名分别累计，未入目录的行仍由分页器照常读取。
 */
#include "APP/apps/books/books_chapters.h"

#include <string.h>

typedef struct
{
    uint32_t Offset;          /**< 下一字符原文位置，未计入尾端残字。 */
    uint32_t Start;
    Books_EncodingTypeDef Encoding;
    uint8_t Tail[BOOKS_ENCODING_PROBE_BYTES + 4U];
    uint32_t Held;
    uint32_t Length;
    uint32_t Source[BOOKS_SCAN_GLYPHS];
    char Line[BOOKS_SCAN_GLYPHS * 4U + 1U];
    uint32_t Bytes;
    uint32_t Count;
    Books_ChapterTypeDef Candidate;
    bool AwaitCouplet;
    bool Sparse;
    uint32_t Repeated;
    bool Explicit;
    bool BadNumbers;
    uint32_t BodyLines;
    bool Overflow;
    Books_ChapterTypeDef *Preview; /**< GUI 只要首个显式章头，不接触后台目录和块首标记。 */
} Books_ParserTypeDef;

static uint8_t marks[BOOKS_MARKS] __attribute__((section(BOOKS_DATA_SECTION)));
static Books_ParserTypeDef scan __attribute__((section(BOOKS_DATA_SECTION)));
static Books_ChapterTypeDef entries[2U * BOOKS_CHAPTERS] __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief 后台接受新书时先收回上次发布的视图。只读 Count 内已完整赋值的条目。
 * @param[in] first 跳过书首 BOM 和空行的首个原文字节。
 * @param[in] encoding 首屏会话编码，ASCII 前缀时可为未定。
 */
void books_chapters_begin(uint32_t first, Books_EncodingTypeDef encoding)
{
    memset(&scan, 0, sizeof(scan));
    scan.Encoding = encoding;
    scan.Start = scan.Offset = first;
}

/**
 * @brief 检查当前完整 UTF-8 字是否在给定字集中。
 * @param[in] text 零结尾的 UTF-8。
 * @param[in] set 相邻排列的候选字符。
 * @return 命中时返回当前字的字节数，空串或未命中返回零。
 */
static unsigned member(const char *text, const char *set)
{
    if (*text == 0)
    {
        return 0U;
    }
    char glyph[5] = {0};
    unsigned bytes = 1U;
    while (((uint8_t)text[bytes] & 0xC0U) == 0x80U)
    {
        ++bytes;
    }
    memcpy(glyph, text, bytes);
    return strstr(set, glyph) != NULL ? bytes : 0U;
}

/**
 * @brief 识别标题末端以连续点线连接页码的目录行，避免误当成正文中的章首。
 * @param[in] line 归一后的完整 UTF-8 行。
 * @return 末尾含点线及十进制页码时为真。
 */
static bool page_reference(const char *line)
{
    unsigned run = 0U;
    unsigned digits = 0U;
    for (const char *p = line; *p != 0; ++p)
    {
        if ((((uint8_t)*p & 0xC0U) == 0x80U) || (*p == ' '))
        {
            continue;
        }
        if (member(p, ".．·…") && !digits)
        {
            ++run;
        }
        else if ((run >= 2U) && member(p, "0123456789０１２３４５６７８９"))
        {
            ++digits;
        }
        else
        {
            run = digits = 0U;
        }
    }
    return digits != 0U;
}

/**
 * @brief 检查以第几章、回、卷开头的标题，拒绝回指前文的短句及带句读的无分隔正文。
 * @param[in] text 已归一空格的短行。
 * @return 章号后的首字节，无法识别返回空指针。
 */
static const char *numbered(const char *text)
{
    if (strncmp(text, "第", 3U) != 0)
    {
        return NULL;
    }
    const char *p = text + 3;
    bool digits = false;
    unsigned n;
    while ((n = member(p, " 0123456789０１２３４５６７８９零〇一二三四五六七八九十百千万萬两兩廿卅壹贰貳叁參肆伍陆陸柒捌玖拾佰仟")) != 0U)
    {
        digits |= *p != ' ';
        p += n;
    }
    if (!digits || (member(p, "章节節卷回部篇") == 0U))
    {
        return NULL;
    }
    p += 3;
    if ((*p != 0) && !member(p, " :：|｜、.．—–-（(【《"))
    {
        if (member(p, "中了的里裏所曾") || !strncmp(p, "提到", 6U) || !strncmp(p, "写道", 6U) ||
            !strncmp(p, "讲到", 6U) || !strncmp(p, "说过", 6U))
        {
            return NULL;
        }
        for (const char *s = p; *s != 0; ++s)
        {
            if ((((uint8_t)*s & 0xC0U) != 0x80U) && member(s, "。！？?!，,；;．"))
            {
                return NULL;
            }
        }
    }
    return p;
}

/**
 * @brief 判定特殊章名与英文 Chapter，要求独立词界与可识别的数字。
 * @param[in] text 已归一空格的短行。
 * @return 是否是允许的标题。
 */
static bool special(const char *text)
{
    const char *p = text;
    if ((*text == 'C') || (*text == 'c'))
    {
        for (const char *q = "chapter "; *q != 0; ++q, ++p)
        {
            if ((*p | 32) != *q || ((*q == ' ') && (*p != ' ')))
            {
                return false;
            }
        }
        const char *digits = member(p, "IVXLCDMivxlcdm") ? "IVXLCDMivxlcdm" : "0123456789０１２３４５６７８９";
        unsigned n;
        if (!member(p, digits))
        {
            return false;
        }
        while ((n = member(p, digits)) != 0U)
        {
            p += n;
        }
    }
    else
    {
        if (strncmp(p, "序章", 6U) && strncmp(p, "楔子", 6U) && strncmp(p, "尾声", 6U) &&
            strncmp(p, "尾聲", 6U) && strncmp(p, "后记", 6U) && strncmp(p, "後記", 6U))
        {
            return false;
        }
        p += 6;
    }
    return (*p == 0) || member(p, " :：|｜、.．—–-（(【《");
}

/**
 * @brief 识别独立的十进制数字或一至九十九的中文数，其他单字与正文不参与排序。
 * @param[in] s 去除两端空格的短行。
 * @return 正整数；零表示不构成分节数字。
 */
static unsigned section_number(const char *s)
{
    unsigned result = 0U;
    if (member(s, "0123456789０１２３４５６７８９"))
    {
        while (*s != 0)
        {
            unsigned n = member(s, "0123456789０１２３４５６７８９");
            if ((n == 0U) || (result >= BOOKS_CHAPTERS))
            {
                return 0U;
            }
            result = result * 10U + (n == 1U ? (unsigned)(*s - '0') : (uint8_t)s[2] - 0x90U);
            s += n;
        }
        return result;
    }
    const char *digits = "一二三四五六七八九";
    unsigned tens = 0U;
    while (*s != 0)
    {
        if (!strncmp(s, "十", 3U) && !tens)
        {
            tens = result ? result : 1U;
            result = 0U;
        }
        else
        {
            if (result || !member(s, digits))
            {
                return 0U;
            }
            for (unsigned i = 0; i < 9U; ++i)
            {
                if (!strncmp(s, digits + 3U * i, 3U))
                {
                    result = i + 1U;
                    break;
                }
            }
        }
        s += 3;
    }
    return tens * 10U + result;
}

/**
 * @brief 只把成对、等格式的短汉字行并到独立的回号，避免把普通首段吞作回目。
 * @param[in] line 已去缩进的下一行。
 * @return 两个四至十三字的分句之间仅有空格时为真。
 */
static bool couplet(const char *line)
{
    unsigned left = 0U;
    unsigned right = 0U;
    while (*line != 0)
    {
        if ((*line == ' ') && !left)
        {
            left = right;
            right = 0U;
            ++line;
            continue;
        }
        Books_CharTypeDef ch = books_decode(BOOKS_ENCODING_UTF8, (const uint8_t *)line, strlen(line), true);
        if ((ch.Codepoint < 0x3400U) || (ch.Codepoint > 0x9FFFU))
        {
            return false;
        }
        ++right;
        line += ch.Bytes;
    }
    return (left >= 4U) && (left <= 13U) && (right >= 4U) && (right <= 13U);
}

/**
 * @brief 登记一个完整候选。比较书首密集列表与后文相同位置的回目，每步只比较本条。
 * @param[in,out] parser 本次调用方独占的行识别状态。
 */
static void append(Books_ParserTypeDef *parser)
{
    parser->AwaitCouplet = false;
    if (parser->Preview != NULL)
    {
        if (parser->Count == 0U)
        {
            *parser->Preview = parser->Candidate;
            parser->Count = 1U;
        }
        return;
    }
    if (parser->Count == 2U * BOOKS_CHAPTERS)
    {
        parser->Overflow = true;
        return;
    }
    if (parser->Explicit)
    {
        if (parser->Count && !parser->BodyLines && !strcmp(entries[parser->Count - 1U].Title, parser->Candidate.Title))
        {
            /* 只去掉目录中相邻的重复项，第二次印出的原文仍按正文排。 */
            return;
        }
        if (!parser->Sparse && !parser->Repeated && (parser->Count >= 2U) &&
            !strcmp(entries[0].Title, parser->Candidate.Title))
        {
            parser->Repeated = parser->Count;
        }
        if (parser->Repeated && (parser->Count < 2U * parser->Repeated) &&
            strcmp(entries[parser->Count - parser->Repeated].Title, parser->Candidate.Title))
        {
            parser->Repeated = 0U;
            parser->Sparse = true;
        }
        parser->Sparse |= (parser->Count != 0U) && (parser->BodyLines > 1U);
    }
    entries[parser->Count++] = parser->Candidate;
    parser->BodyLines = 0U;
}

/**
 * @brief 检查纯分隔线；没有确认为分行回目时仍保留在正文。
 * @param[in] line 归一的非空行。
 * @return 至少四个连续装饰字符时为真。
 */
static bool divider(const char *line)
{
    unsigned n;
    unsigned count = 0U;
    while ((n = member(line, "-_=─—*")) != 0U)
    {
        line += n;
        ++count;
    }
    return !*line && (count >= 4U);
}

/**
 * @brief 每个换行或文件末尾处理一次。暂存独占一行的回号，待下一个非空行判定是否分行。
 * @param[in,out] parser 本次调用方独占的行识别状态。
 */
static void finish_line(Books_ParserTypeDef *parser)
{
    if (parser->Length == 0U)
    {
        return;
    }
    const char *line = parser->Line;
    if ((parser->Length <= BOOKS_SCAN_GLYPHS) && (parser->Line[parser->Bytes - 1U] == ' '))
    {
        --parser->Bytes;
        --parser->Length;
    }
    parser->Line[parser->Bytes] = 0;
    if ((parser->Length <= BOOKS_SCAN_GLYPHS) && divider(line))
    {
        return;
    }
    if (parser->AwaitCouplet)
    {
        size_t bytes = strlen(parser->Candidate.Title);
        if ((parser->Length <= 27U) && (bytes + 1U + parser->Bytes < sizeof(parser->Candidate.Title)) && couplet(line))
        {
            parser->Candidate.Split = (uint8_t)bytes;
            parser->Candidate.Title[bytes] = ' ';
            strcpy(parser->Candidate.Title + bytes + 1U, line);
            parser->Candidate.Body = parser->Offset;
            append(parser);
            return;
        }
        append(parser);
    }
    if (parser->Length > BOOKS_SCAN_GLYPHS)
    {
        ++parser->BodyLines;
        return;
    }
    uint32_t body = parser->Offset;
    const char *suffix = numbered(line);
    bool is_hui = (suffix != NULL) && !strncmp(suffix - 3, "回", 3U);
    if (is_hui && *suffix)
    {
        char *story = strstr(suffix, " 話說");
        if (story == NULL)
        {
            story = strstr(suffix, " 话说");
        }
        if ((story != NULL) && (story - suffix >= 7))
        {
            *story = 0;
            parser->Length = 0U;
            for (const char *p = line; p < story; ++p)
            {
                parser->Length += ((uint8_t)*p & 0xC0U) != 0x80U;
            }
            body = parser->Source[parser->Length + 1U];
        }
    }
    if (parser->Length > BOOKS_TITLE_GLYPHS)
    {
        ++parser->BodyLines;
        return;
    }
    if ((suffix != NULL) || special(line))
    {
        if (page_reference(line))
        {
            return;
        }
        if (!parser->Explicit)
        {
            parser->Explicit = true;
            parser->Count = 0U;
        }
    }
    else
    {
        unsigned value = parser->Explicit ? 0U : section_number(line);
        if (value == 0U)
        {
            ++parser->BodyLines;
            return;
        }
        parser->BadNumbers |= (value != parser->Count + 1U) || ((parser->Count != 0U) && !parser->BodyLines);
        if (parser->BadNumbers)
        {
            return;
        }
    }
    parser->Candidate.Split = 0U;
    parser->Candidate.Start = parser->Start;
    parser->Candidate.Body = body;
    strcpy(parser->Candidate.Title, line);
    parser->AwaitCouplet = is_hui && !*suffix;
    if (!parser->AwaitCouplet)
    {
        append(parser);
    }
}

/**
 * @brief 折叠标题空格，按原始字节推进。长行越过上限后只找换行。
 * @param[in] ch 完整的原文字符及其 UTF-8 表示。
 * @param[in,out] parser 本次调用方独占的行识别状态。
 */
static void consume(Books_ParserTypeDef *parser, Books_CharTypeDef ch)
{
    uint32_t offset = parser->Offset;
    parser->Offset += ch.Bytes;
    /* 记录跨过块首的完整字符，包括 CRLF 与 GBK 歧义尾字节。恰在边界结束时无需回退。 */
    uint32_t index = parser->Offset / BOOKS_BLOCK_BYTES;
    if (!parser->Preview && (index < BOOKS_MARKS) && (index != offset / BOOKS_BLOCK_BYTES))
    {
        marks[index] = parser->Offset % BOOKS_BLOCK_BYTES ? index * BOOKS_BLOCK_BYTES - offset : 0U;
    }
    if (ch.Codepoint == '\n')
    {
        finish_line(parser);
        parser->Start = parser->Offset;
        parser->Bytes = parser->Length = 0U;
        return;
    }
    if (parser->Length > BOOKS_SCAN_GLYPHS)
    {
        return;
    }
    if ((ch.Codepoint == ' ') || (ch.Codepoint == '\t') || (ch.Codepoint == 0x3000U))
    {
        if ((parser->Bytes == 0U) || (parser->Line[parser->Bytes - 1U] == ' '))
        {
            return;
        }
        ch.Length = 1U;
        ch.Text[0] = ' ';
    }
    if (parser->Length++ < BOOKS_SCAN_GLYPHS)
    {
        parser->Source[parser->Length - 1U] = offset;
        memcpy(parser->Line + parser->Bytes, ch.Text, ch.Length);
        parser->Bytes += ch.Length;
    }
}

/**
 * @brief GUI 在当前原文窗口内找首个明确章头。与后台复用逐字和逐行判定，不发布全书推断。
 * @param[in] encoding 当前会话编码，未定时仅传入共通前缀。
 * @param[in] src 从可信字符边界开始的原文。
 * @param[in,out] length 可用字节数，末尾未完短行留给下一窗口。
 * @param[in] offset 窗口首字节在书中的位置。
 * @param[in] line_start 窗口从自然段首开始，换页折行不算。
 * @param[in] eof 是否已抵达文件末尾。
 * @return GUI 独占至下一次调用的首个章头，未命中返回空。
 */
const Books_ChapterTypeDef *books_chapters_preview(Books_EncodingTypeDef encoding, const uint8_t *src,
                                                  uint32_t *length, uint32_t offset, bool line_start, bool eof)
{
    static Books_ParserTypeDef window __attribute__((section(BOOKS_DATA_SECTION)));
    static Books_ChapterTypeDef heading __attribute__((section(BOOKS_DATA_SECTION)));
    memset(&window, 0, sizeof(window));
    window.Preview = &heading;
    window.Explicit = true;
    window.Start = window.Offset = offset;
    window.Length = line_start ? 0U : BOOKS_SCAN_GLYPHS + 1U;
    for (uint32_t pos = 0; pos < *length && !window.Count;)
    {
        Books_CharTypeDef ch = books_decode(encoding, src + pos, *length - pos, eof);
        if (!ch.Bytes)
        {
            break;
        }
        consume(&window, ch);
        pos += ch.Bytes;
    }
    if (eof && !window.Count)
    {
        finish_line(&window);
    }
    if (!window.Count)
    {
        /* 短行可能横跨原文块。回号另留一行给分行回目，合计不能超过保留窗口。 */
        uint32_t start = window.AwaitCouplet ? window.Candidate.Start : window.Start;
        if (!eof && (window.Length <= BOOKS_SCAN_GLYPHS) && (*length - (start - offset) < BOOKS_BLOCK_BYTES))
        {
            *length = start - offset;
        }
        else if (window.AwaitCouplet)
        {
            append(&window);
        }
    }
    return window.Count ? &heading : NULL;
}

/**
 * @brief 与首屏共用探测策略。编码未定时只消费公共前缀，保留歧义样本及可能的跨块 CR。
 * @param[in] src 从已知字符边界起的原文。
 * @param[in] length 可用原文字节。
 * @param[in] eof 是否到文件末尾。
 * @return 本轮已消费的原文字节数。
 */
static uint32_t feed_prefix(const uint8_t *src, uint32_t length, bool eof)
{
    if (scan.Encoding == BOOKS_ENCODING_UNKNOWN)
    {
        uint32_t shared;
        scan.Encoding = books_probe_encoding(src, length, eof, &shared);
        if (scan.Encoding == BOOKS_ENCODING_UNKNOWN)
        {
            length = shared;
        }
    }
    uint32_t pos = 0U;
    while (pos < length)
    {
        Books_CharTypeDef ch = books_decode(scan.Encoding, src + pos, length - pos, eof);
        if (ch.Bytes == 0U)
        {
            break;
        }
        consume(&scan, ch);
        pos += ch.Bytes;
    }
    return pos;
}

/**
 * @brief 后台在可信边界顺序解码，分块尾部不足一个字时留到下一块，文件结束才交出目录。
 * @param[in] src 本次预取的连续原文字节。
 * @param[in] length 本块实际长度。
 * @param[in] eof 是否到达文件结束。
 * @return 未完成、完整只读目录、无章或失败。新一轮 begin 前目录不再修改。
 */
Books_IndexTypeDef books_chapters_feed(const uint8_t *src, uint32_t length, bool eof)
{
    while (scan.Held && (length || eof))
    {
        uint32_t free = sizeof(scan.Tail) - scan.Held;
        uint32_t take = length < free ? length : free;
        memcpy(scan.Tail + scan.Held, src, take);
        scan.Held += take;
        src += take;
        length -= take;
        uint32_t used = feed_prefix(scan.Tail, scan.Held, eof && !length);
        scan.Held -= used;
        memmove(scan.Tail, scan.Tail + used, scan.Held);
    }
    if (length)
    {
        uint32_t used = feed_prefix(src, length, eof);
        scan.Held = length - used;
        memcpy(scan.Tail, src + used, scan.Held);
    }
    if (!eof)
    {
        return (Books_IndexTypeDef){.State = BOOKS_INDEX_PENDING};
    }
    finish_line(&scan);
    if (scan.AwaitCouplet)
    {
        append(&scan);
    }
    if (!scan.Explicit && (scan.BadNumbers || (scan.Count < 3U)))
    {
        scan.Count = 0U;
    }
    if (scan.Overflow)
    {
        return (Books_IndexTypeDef){.State = BOOKS_INDEX_ERROR, .Marks = marks, .Encoding = scan.Encoding};
    }
    uint32_t skip = scan.Count >= 2U * scan.Repeated ? scan.Repeated : 0U;
    return (Books_IndexTypeDef){scan.Count ? BOOKS_INDEX_READY : BOOKS_INDEX_EMPTY, scan.Count - skip, entries + skip,
                                marks, scan.Encoding};
}
