/**
 * @file text_samples.h
 * @brief 自造的等价文本，供分页、章节和续读主机用例共用。
 */
#ifndef BOOKS_TEST_TEXT_SAMPLES_H
#define BOOKS_TEST_TEXT_SAMPLES_H

#include "APP/apps/books/books_text.h"

typedef struct
{
    Books_EncodingTypeDef Encoding;
    const char *Source;
    uint32_t Start;
    uint32_t NextPage;
    uint32_t End;
} Books_TestTextTypeDef;

#define BOOKS_TEST_UTF8_TEXT "ASCII\r\n第一章\r\n东港\r\nThe end."
#define BOOKS_TEST_UTF8_BOM "\xef\xbb\xbf"

static const Books_TestTextTypeDef books_test_texts[] = {
    {BOOKS_ENCODING_UTF8, BOOKS_TEST_UTF8_TEXT, 0, 18, 34},
    {BOOKS_ENCODING_UTF8, BOOKS_TEST_UTF8_BOM BOOKS_TEST_UTF8_TEXT, 3, 21, 37},
    {BOOKS_ENCODING_GBK, "ASCII\r\n\xb5\xda\xd2\xbb\xd5\xc2\r\n\xb6\xab\xb8\xdb\r\nThe end.", 0, 15, 29}
};

#endif /* BOOKS_TEST_TEXT_SAMPLES_H */
