/**
 * @file test_chapters.c
 * @brief 用短读与完整输入核对目录条目、章首与章名后正文起点。
 */
#include "APP/apps/books/books_chapters.h"

#include "Tests/books/text_samples.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/**
 * @brief 50 MiB 的万章书按行生成，逐章核对首行、边界和末章。常量正文不需要整书驻留。
 */
static void test_large_book(void)
{
    static uint8_t source[5243];
    Books_IndexTypeDef index = {0};
    books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
    for (unsigned i = 0; i < 10000; ++i)
    {
        unsigned bytes = i < 8800 ? 5243 : 5242;
        int title = snprintf((char *)source, sizeof(source), "第%05u章\n", i + 1);
        memset(source + title, 'x', bytes - title - 1);
        source[bytes - 1] = '\n';
        index = books_chapters_feed(source, 4096, false);
        assert(index.State == BOOKS_INDEX_PENDING);
        index = books_chapters_feed(source + 4096, bytes - 4096, i == 9999);
    }
    assert(index.State == BOOKS_INDEX_READY && index.Count == 10000);
    unsigned offset = 0;
    for (unsigned i = 0; i < 10000; ++i)
    {
        assert(index.Entries[i].Start == offset && index.Entries[i].Body == offset + 12);
        offset += i < 8800 ? 5243 : 5242;
    }
    assert(offset == 50U * 1024U * 1024U && !strcmp(index.Entries[9999].Title, "第10000章"));
}

/**
 * @brief 任意分块均应在原文位置识别混排标题，不能把正文叙述当作回目。
 * @return 通过返回零。
 */
int main(void)
{
    const char book[] = "引言\r\n　 第 １２　章：初见\r\n第四回中曾提到远航。\n第二卷 海\nCHAPTER XIV | Snow";
    for (unsigned split = 1; split < sizeof(book); split++)
    {
        books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
        books_chapters_feed((const uint8_t *)book, split, false);
        Books_IndexTypeDef index = books_chapters_feed((const uint8_t *)book + split, sizeof(book) - 1 - split, true);
        assert(index.State == BOOKS_INDEX_READY && index.Count == 3);
        assert(index.Entries[0].Start == sizeof("引言\r\n") - 1);
        assert(index.Entries[0].Body == sizeof("引言\r\n　 第 １２　章：初见\r\n") - 1);
        assert(strcmp(index.Entries[0].Title, "第 １２ 章：初见") == 0);
        assert(strcmp(index.Entries[1].Title, "第二卷 海") == 0);
        assert(strcmp(index.Entries[2].Title, "CHAPTER XIV | Snow") == 0);
        assert(index.Entries[2].Body == sizeof(book) - 1);
    }
    const char numeric[] = "一\n甲\n二\n乙\n三\n丙";
    books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
    Books_IndexTypeDef index = books_chapters_feed((const uint8_t *)numeric, sizeof(numeric) - 1, true);
    assert(index.State == BOOKS_INDEX_READY && index.Count == 3 && index.Entries[1].Start == 8);
    const char *invalid[] = {"一\n二\n三", "一\n甲\n三\n乙\n四", "二\n甲\n三\n乙\n四", "一\n甲\n二\n乙"};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(*invalid); i++)
    {
        books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
        index = books_chapters_feed((const uint8_t *)invalid[i], strlen(invalid[i]), true);
        assert(index.State == BOOKS_INDEX_EMPTY && index.Count == 0);
    }
    books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
    assert(books_chapters_feed((const uint8_t *)numeric, sizeof(numeric) - 1, false).State == BOOKS_INDEX_PENDING);
    index = books_chapters_feed((const uint8_t *)"\n后记", 7, true);
    assert(index.Count == 1 && strcmp(index.Entries[0].Title, "后记") == 0);
    const char repeated[] = "目录\n序章\n第一回 早春\n第二回 夏\n序章\n引言\n第一回 早春\n----\n第一回 早春\n正文\n第二回 夏\n正文二";
    books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
    index = books_chapters_feed((const uint8_t *)repeated, sizeof(repeated) - 1, true);
    assert(index.Count == 3 && index.Entries[0].Start == sizeof("目录\n序章\n第一回 早春\n第二回 夏\n") - 1);
    const char split_title[] = "第四回\n-----\r\n\n长风穿竹林　远山横水面\n原文\n第五回　春日赏梅　秋夜听雨 話說山里有座庙。";
    books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
    index = books_chapters_feed((const uint8_t *)split_title, sizeof(split_title) - 1, true);
    assert(index.Count == 2);
    assert(strcmp(index.Entries[0].Title, "第四回 长风穿竹林 远山横水面") == 0);
    assert(strncmp(split_title + index.Entries[0].Body, "原文", 6) == 0);
    assert(strcmp(index.Entries[1].Title, "第五回 春日赏梅 秋夜听雨") == 0);
    assert(strcmp(split_title + index.Entries[1].Body, "話說山里有座庙。") == 0);
    const char toc[] = "第一章……12\n第二章 .... 29\n第三章···０３\n序章之前\nChapter in the garden";
    books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
    index = books_chapters_feed((const uint8_t *)toc, sizeof(toc) - 1, true);
    assert(index.State == BOOKS_INDEX_EMPTY);
    for (unsigned i = 0; i < sizeof(books_test_texts) / sizeof(*books_test_texts); ++i)
    {
        const Books_TestTextTypeDef *book = &books_test_texts[i];
        const uint8_t *bytes = (const uint8_t *)book->Source;
        for (uint32_t split = book->Start; split <= book->End; ++split)
        {
            books_chapters_begin(book->Start, book->Start ? BOOKS_ENCODING_UTF8 : BOOKS_ENCODING_UNKNOWN);
            books_chapters_feed(bytes + book->Start, split - book->Start, false);
            index = books_chapters_feed(bytes + split, book->End - split, true);
            assert(index.State == BOOKS_INDEX_READY && index.Count == 1);
            assert(index.Encoding == book->Encoding);
            assert(!strcmp(index.Entries[0].Title, "第一章"));
            assert(index.Entries[0].Start == book->Start + 7 && index.Entries[0].Body == book->NextPage);
        }
    }
    /* 首字既可能是 UTF-8，也可能是 GBK。逐字节提交，首个有效 GBK 证据在探测窗口末段。 */
    const char ambiguous[] = "\xc2\xa9" "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz\r\n"
                             "\xb5\xda\xd2\xbb\xd5\xc2\r\n\xb6\xab\xb8\xdb";
    books_chapters_begin(0, BOOKS_ENCODING_UNKNOWN);
    for (unsigned i = 0; i < sizeof(ambiguous) - 1; ++i)
    {
        index = books_chapters_feed((const uint8_t *)ambiguous + i, 1, i == sizeof(ambiguous) - 2);
    }
    assert(index.Encoding == BOOKS_ENCODING_GBK && index.Count == 1);
    assert(index.Entries[0].Start == 56 && index.Entries[0].Body == 64);
    assert(!strcmp(index.Entries[0].Title, "第一章"));
    test_large_book();
    return 0;
}
