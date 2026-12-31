/**
 * @file test_books.c
 * @brief 用假 SD 目录和卷事件驱动真实应用步骤，从 GUI 使用的格子观察完整书架与选书。
 */
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/gui/gui_books.h"
#include "APP/apps/books/books_page.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_directory.h"
#include "Service/filesystem/filesystem_file.h"
#include "Tests/stubs/freertos/freertos_stub.h"
#include "Tests/stubs/lock_env/lock_env_stub.h"
#include "Tests/books/text_samples.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static Volume_StatusTypeDef sd;
static const char *files[64];
static size_t cursor;
static char parent[256];
static unsigned calls;
static Books_ShelfTypeDef shelf;
static uint32_t seen;
static bool change_card;
static bool remount_on_open;
static bool remove_on_measure;
static bool remount_on_directory;
static bool directory_close_error;
static Service_StatusTypeDef open_status;
static Service_StatusTypeDef read_status;
static unsigned wakes;
static unsigned bytes_read;
static bool opened;
static bool read_busy;
static bool close_busy;
static bool read_error;
static uint64_t file_size = 50U * 1024U * 1024U;
static unsigned offset;
static const char *content;
static unsigned short_read;
static Service_GUI_ReaderStateTypeDef visible;
static char text[BOOKS_PAGE_BYTES];
static char shelf_message[96];
static uint16_t shown;

/**
 * @brief 只记录应用送给渲染器的可见内容。
 * @param[in] state 阅读状态。
 * @param[in] body 正文或 NULL。
 * @return 同步接收成功。
 */
Service_StatusTypeDef Service_GUI_ReaderApply(Service_GUI_ReaderStateTypeDef state, const char *body)
{
    visible = state;
    strcpy(text, state == SERVICE_GUI_READER_TEXT ? body : "");
    return SERVICE_OK;
}

/**
 * @brief 记录应用实际交给显示层的书架数量和空状态。
 * @param[in] items 书名数组。
 * @param[in] count 书架数量。
 * @param[in] summary 计数。
 * @param[in] message 空状态。
 * @return 接收成功。
 */
Service_StatusTypeDef Service_GUI_BooksApply(const Service_GUI_BookTypeDef *items,
                                            uint16_t count, const char *summary, const char *message)
{
    assert(items != NULL && count <= SERVICE_GUI_BOOKS_MAX && summary != NULL && message != NULL);
    shown = count;
    strcpy(shelf_message, message);
    return SERVICE_OK;
}

/**
 * @brief 假卡中仅第二本同名书可打开。
 * @param[in] volume 目标卷。
 * @param[in] path 相对路径。
 * @param[in] mode 打开模式。
 * @param[out] file 成功时占用唯一文件槽。
 * @return 路径有效时成功，否则文件不存在。
 */
Service_StatusTypeDef Service_Filesystem_OpenFile(Service_Filesystem_VolumeTypeDef volume,
                                                  const char *path, Service_Filesystem_FileModeTypeDef mode,
                                                  Service_Filesystem_FileHandleTypeDef *file)
{
    assert(volume == SERVICE_FILESYSTEM_VOLUME_SD && mode == SERVICE_FILESYSTEM_FILE_MODE_READ);
    assert(!opened);
    if (strcmp(path, "Books/Z/Same.txt") != 0)
    {
        return SERVICE_NOT_FOUND;
    }
    if (remount_on_open)
    {
        /* 请求按旧卷发出，等过卷闸才在新卡上打开了同一路径。 */
        sd.Sequence += 2;
        remount_on_open = false;
    }
    file->Token = sd.Sequence;
    opened = true;
    offset = 0;
    return SERVICE_OK;
}

/**
 * @brief 假定介质中是长篇，无需构造整本。
 * @param[in] file 当前文件令牌。
 * @param[out] size 文件长度。
 * @return 成功。
 */
Service_StatusTypeDef Service_Filesystem_GetFileSize(Service_Filesystem_FileHandleTypeDef file, uint64_t *size)
{
    assert(opened && file.Token == sd.Sequence);
    *size = file_size;
    return SERVICE_OK;
}

/**
 * @brief 假卷绝对定位，仅接受实际范围内的字节。
 * @param[in] file 文件令牌。
 * @param[in] target 字节偏移。
 * @return 成功。
 */
Service_StatusTypeDef Service_Filesystem_SeekFile(Service_Filesystem_FileHandleTypeDef file, uint64_t target)
{
    assert(opened && file.Token == sd.Sequence && target <= file_size);
    offset = (unsigned)target;
    return SERVICE_OK;
}

/**
 * @brief 按需提供给定文本或循环字母构成的长正文。
 * @param[in] file 当前文件令牌。
 * @param[out] buffer 接收区。
 * @param[in] requested 请求字节数。
 * @param[out] transferred 实际字节数。
 * @return 成功、忙或注入的读取错误。
 */
Service_StatusTypeDef Service_Filesystem_ReadFile(Service_Filesystem_FileHandleTypeDef file, void *buffer,
                                                  uint32_t requested, uint32_t *transferred)
{
    assert(opened && file.Token == sd.Sequence);
    if (read_busy || read_error)
    {
        return read_busy ? SERVICE_BUSY : SERVICE_ERROR;
    }
    assert(requested > 0 && requested <= 2048 && requested + offset <= file_size);
    if (content == NULL)
    {
        for (unsigned i = 0; i < requested; i++)
        {
            ((char *)buffer)[i] = 'A' + ((offset + i) % 26);
        }
    }
    else
    {
        if (offset == 0 && short_read != 0 && short_read < requested)
        {
            requested = short_read;
        }
        memcpy(buffer, content + offset, requested);
    }
    offset += requested;
    bytes_read += requested;
    *transferred = requested;
    return SERVICE_OK;
}

/**
 * @brief 释放唯一假卡文件槽。
 * @param[in] file 当前文件令牌。
 * @return 成功或注入的关闭忙。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    if (file.Token != sd.Sequence)
    {
        return SERVICE_INVALID_HANDLE;
    }
    assert(opened);
    if (close_busy)
    {
        return SERVICE_BUSY;
    }
    opened = false;
    return SERVICE_OK;
}

/**
 * @brief 替身记录 GUI 写入需求后唤醒前台的次数。
 */
void foreground_task_wake(void)
{
    wakes++;
}

/**
 * @brief 卷事件替身，只允许查询 SD。
 * @param[in] volume 被查询卷。
 * @return 当前假卡状态。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    assert(volume == VOLUME_ID_SD);
    return sd;
}

/**
 * @brief 假目录一次只允许一个句柄，验证根路径。
 * @param[in] volume 目标卷。
 * @param[in] path 卷内相对目录。
 * @param[out] directory 当前代次句柄。
 * @return 成功或指定的开目录错误和忙状态。
 */
Service_StatusTypeDef Service_Filesystem_OpenDirectory(Service_Filesystem_VolumeTypeDef volume,
                                                       const char *path,
                                                       Service_Filesystem_DirectoryHandleTypeDef *directory)
{
    calls++;
    assert(volume == SERVICE_FILESYSTEM_VOLUME_SD);
    assert(strcmp(path, "Books") == 0 || strncmp(path, "Books/", 6) == 0);
    assert(parent[0] == 0);
    if (open_status != SERVICE_OK)
    {
        return open_status;
    }
    if (remount_on_directory)
    {
        sd.Sequence += 2;
        remount_on_directory = false;
    }
    strcpy(parent, path);
    cursor = 0;
    directory->Token = sd.Sequence;
    return SERVICE_OK;
}

/**
 * @brief 表中用尾斜杠区分目录，按录入顺序返回直接子项。
 * @param[in] directory 打开的目录。
 * @param[out] entry 单个条目，末尾为空。
 * @return 正常读出或指定的读取错误。
 */
Service_StatusTypeDef Service_Filesystem_ReadDirectory(Service_Filesystem_DirectoryHandleTypeDef directory,
                                                       Service_Filesystem_DirectoryEntryTypeDef *entry)
{
    const size_t length = strlen(parent);
    calls++;
    assert(directory.Token == sd.Sequence);
    memset(entry, 0, sizeof(*entry));
    if (read_status != SERVICE_OK)
    {
        return read_status;
    }
    while (files[cursor] != NULL)
    {
        const char *path = files[cursor++];
        if (strncmp(path, parent, length) == 0 && path[length] == '/')
        {
            const char *name = path + length + 1;
            const char *slash = strchr(name, '/');
            if (name[0] != 0 && (slash == NULL || slash[1] == 0))
            {
                strcpy(entry->Name, name);
                if (slash != NULL)
                {
                    entry->IsDirectory = true;
                    entry->Name[slash - name] = 0;
                }
                break;
            }
        }
    }
    return SERVICE_OK;
}

/**
 * @brief 标记唯一槽释放。
 * @param[in] directory 当前目录令牌。
 * @return 成功、换卡失效或关闭失败且仍占槽。
 */
Service_StatusTypeDef Service_Filesystem_CloseDirectory(Service_Filesystem_DirectoryHandleTypeDef directory)
{
    calls++;
    if (directory_close_error)
    {
        return SERVICE_ERROR;
    }
    parent[0] = 0;
    if (change_card)
    {
        sd.Sequence += 2;
        files[0] = "Books/New.txt";
        files[1] = NULL;
        change_card = false;
        return SERVICE_OK;
    }
    return directory.Token == sd.Sequence ? SERVICE_OK : SERVICE_INVALID_HANDLE;
}

/**
 * @brief 驱动到后台休眠，断言步长、收尾与可见结果。
 */
static void scan(void)
{
    for (unsigned i = 0; i < 500; ++i)
    {
        calls = 0;
        uint32_t wait = books_background_step();
        assert(calls <= 1);
        if (wait == UINT32_MAX)
        {
            assert(parent[0] == 0);
            assert(ui_cell_read_if_changed(&books_shelf_cell, &shelf, &seen));
            assert(shelf.VolumeSequence == sd.Sequence);
            return;
        }
    }
    assert(0 && "scan did not finish");
}

/**
 * @brief 假字库按半角与全角计宽，AV 相邻时收紧一个单位。
 * @param[in] cp 当前码点。
 * @param[in] next 下一码点，行末为零。
 * @return 排版前进量。
 */
static uint16_t glyph_width(uint32_t cp, uint32_t next)
{
    if (cp == 'A' && next == 'V')
    {
        return 1;
    }
    return cp < 128 ? 2 : 4;
}

/**
 * @brief 假屏可容两行，每行十六个半角字。
 * @param[out] metrics 可见范围及字宽。
 * @return 字库可用。
 */
Service_StatusTypeDef Service_GUI_ReaderMeasure(Service_GUI_ReaderMetricsTypeDef *metrics)
{
    if (remove_on_measure)
    {
        remove_on_measure = false;
        opened = false;
        sd.Mounted = false;
        sd.Sequence++;
    }
    *metrics = (Service_GUI_ReaderMetricsTypeDef){32, 2, glyph_width};
    return SERVICE_OK;
}

/**
 * @brief 一页两行，按原文字节定位，回退一个字避免逗号起行，保留 CRLF 之后的正文。
 */
static void test_page(void)
{
    const Service_GUI_ReaderMetricsTypeDef metrics = {12, 2, glyph_width};
    const char source[] = "甲乙丙，丁\r\nAV12345";
    Books_PageTypeDef page = {0};
    assert(books_page_feed(&page, &metrics, (const uint8_t *)source, sizeof(source) - 1, true));
    assert(strcmp(page.Text, "甲乙\n丙，丁") == 0);
    assert(page.Start == 0 && page.End == 17);
}

/**
 * @brief 每个原文字节都试一次分块，核对每一页的半开范围和完整断行，包括 CR、CRLF、缩进与末尾残字。
 */
static void test_all_splits(void)
{
    const char source[] = "甲\r\n\r\n \t\n\n  乙\rAV1\n丙丁。X\xf0";
    const Service_GUI_ReaderMetricsTypeDef metrics = {9, 3, glyph_width};
    const char *expected[] = {"甲\n\n  乙", "AV1\n丙\n丁。", "X?"};
    const size_t boundaries[] = {0, sizeof("甲\r\n\r\n \t\n\n  乙\r") - 1, sizeof(source) - 3, sizeof(source) - 1};
    for (size_t split = 1; split < sizeof(source); split++)
    {
        for (size_t i = 0; i < 3; i++)
        {
            Books_PageTypeDef page = {.Start = boundaries[i], .End = boundaries[i]};
            bool done = false;
            if (split > page.Start)
            {
                done = books_page_feed(&page, &metrics, (const uint8_t *)source + page.Start, split - page.Start, false);
            }
            if (!done)
            {
                assert(books_page_feed(&page, &metrics, (const uint8_t *)source + page.End,
                                       sizeof(source) - 1 - page.End, true));
            }
            assert(page.Start == boundaries[i] && page.End == boundaries[i + 1]);
            assert(strcmp(page.Text, expected[i]) == 0);
        }
    }
    const Service_GUI_ReaderMetricsTypeDef narrow = {5, 1, glyph_width};
    Books_PageTypeDef page = {0};
    assert(books_page_feed(&page, &narrow, (const uint8_t *)"AV1X", 4, true));
    assert(page.End == 3 && strcmp(page.Text, "AV1") == 0);
}

/**
 * @brief 真实任务推进一页，等待下一次可见提交，不窥视任务状态。
 * @param[in] command 本次选书或翻页输入。
 */
static void show_page(Service_GUI_InputCommandTypeDef command)
{
    const Service_GUI_InputTypeDef action = {command, 1};
    text[0] = 0;
    gui_books_step(&action);
    for (unsigned i = 0; i < 300 && text[0] == 0; i++)
    {
        books_foreground_step();
        gui_books_step(NULL);
    }
    assert(visible == SERVICE_GUI_READER_TEXT && text[0] != 0);
}

/** @brief 前台已送出首块，下一帧前拔卡。即使后台尚未调度，也不得出现旧正文或重选旧书。 */
static void test_removal_before_first_frame(void)
{
    const Service_GUI_InputTypeDef select = {SERVICE_GUI_INPUT_BOOK_SELECT, 1};
    content = "Old";
    file_size = strlen(content);
    gui_books_step(&select);
    assert(visible == SERVICE_GUI_READER_OPENING);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    sd.Mounted = false;
    sd.Sequence++;
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && shown == 0 && strstr(shelf_message, "No SD card"));
    gui_books_step(&select);
    assert(visible == SERVICE_GUI_READER_CLOSED);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    scan();
    sd.Mounted = true;
    sd.Sequence++;
    gui_books_step(NULL);
    assert(shown == 0 && strstr(shelf_message, "Scanning"));
    scan();
    gui_books_step(&select);
    assert(visible == SERVICE_GUI_READER_CLOSED && shown == shelf.Count && shown == 30);
}

/** @brief 同一条打开请求跨过换卡，拿到新卷的令牌只能关，不能按旧需求读新卡。 */
static void test_remount_during_open(void)
{
    const Service_GUI_InputTypeDef select = {SERVICE_GUI_INPUT_BOOK_SELECT, 1};
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    unsigned before = bytes_read;
    content = "New";
    file_size = strlen(content);
    remount_on_open = true;
    close_busy = true;
    gui_books_step(&select);
    assert(books_foreground_step() == 10 && opened);
    assert(bytes_read == before);
    gui_books_step(&select);
    assert(visible == SERVICE_GUI_READER_CLOSED && !shown && strstr(shelf_message, "Scanning"));
    scan();
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && shown == 30);
    assert(books_foreground_step() == 10 && bytes_read == before);
    close_busy = false;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "New") == 0 && bytes_read == before + 3 && !opened);
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX);
}

/** @brief GUI 已取走结果，解码字库期间卷任务抢占并卸载，交给下一帧的必须是无卡书架。 */
static void test_removal_during_font_load(void)
{
    const Service_GUI_InputTypeDef select = {SERVICE_GUI_INPUT_BOOK_SELECT, 1};
    content = NULL;
    file_size = 4096;
    gui_books_step(&select);
    assert(books_foreground_step() == UINT32_MAX && opened);
    remove_on_measure = true;
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && !shown && strstr(shelf_message, "No SD card"));
    assert(books_foreground_step() == UINT32_MAX && !opened);
    sd.Mounted = true;
    sd.Sequence++;
    scan();
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && shown == 30);
}

/** @brief 重扫打开目录时再次换卡，关闭跨闸取得的令牌失败后仍要重试，随后扫描中拔卡。 */
static void test_removal_during_scan(void)
{
    sd.Sequence += 2;
    remount_on_directory = true;
    assert(books_background_step() == 0 && parent[0]);
    gui_books_step(NULL);
    assert(!shown && strstr(shelf_message, "Scanning"));
    directory_close_error = true;
    assert(books_background_step() == 10 && parent[0]);
    directory_close_error = false;
    assert(books_background_step() == 0 && !parent[0]);
    assert(books_background_step() == 0 && parent[0]);
    sd.Mounted = false;
    sd.Sequence++;
    gui_books_step(NULL);
    assert(!shown && strstr(shelf_message, "No SD card"));
    scan();
    assert(!parent[0] && !shelf.Count && shelf.State == BOOKS_NO_CARD);
    sd.Mounted = true;
    sd.Sequence++;
    read_status = SERVICE_ERROR;
    assert(books_background_step() == 0 && parent[0]);
    assert(books_background_step() == 0 && parent[0]);
    directory_close_error = true;
    assert(books_background_step() == 10 && parent[0]);
    directory_close_error = false;
    read_status = SERVICE_OK;
    scan();
    gui_books_step(NULL);
    assert(!shown && strstr(shelf_message, "Can't read Books"));
    sd.Sequence += 2;
    scan();
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && shown == 30);
}

/** @brief 连按翻页，续块已发布但尚未采收时换卡；新书首块到来前，旧块和旧操作均不应生效。 */
static void test_remount_with_late_block(void)
{
    const Service_GUI_InputTypeDef select = {SERVICE_GUI_INPUT_BOOK_SELECT, 1};
    const Service_GUI_InputTypeDef next = {SERVICE_GUI_INPUT_BOOK_NEXT, 0};
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = NULL;
    file_size = 4096;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    for (unsigned i = 1; i < 31; i++)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    }
    gui_books_step(&next);
    gui_books_step(&next);
    gui_books_step(&next);
    assert(books_foreground_step() == UINT32_MAX && opened && offset == 2048);
    opened = false;
    sd.Sequence += 2;
    gui_books_step(&next);
    assert(visible == SERVICE_GUI_READER_CLOSED && !shown && strstr(shelf_message, "Scanning"));
    scan();
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && shown == 30);
    static char replacement[4097];
    memset(replacement, 'x', 4096);
    memcpy(replacement, "New!", 4);
    content = replacement;
    gui_books_step(&select);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_OPENING && !text[0]);
    assert(books_foreground_step() == 0 && !opened);
    assert(books_foreground_step() == UINT32_MAX && opened && offset == 1024);
    gui_books_step(NULL);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_TEXT && strncmp(text, "New!", 4) == 0);

    /* Books 返回后关闭尚忙就拔卡。卸载已释放文件槽，旧令牌失效不能阻止下一次打开。 */
    gui_books_step(&back);
    close_busy = true;
    assert(books_foreground_step() == 10 && opened);
    close_busy = false;
    opened = false;
    sd.Mounted = false;
    sd.Sequence++;
    assert(books_foreground_step() == UINT32_MAX && !opened);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && !shown && strstr(shelf_message, "No SD card"));
    sd.Mounted = true;
    sd.Sequence++;
    scan();
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && shown == 30);
}

/** @brief 三种编码显示同一内容，穷举断块位置并比对各自的原文页界。 */
static void test_equivalent_text_pages(void)
{
    const Service_GUI_ReaderMetricsTypeDef metrics = {32, 2, glyph_width};
    for (unsigned i = 0; i < sizeof(books_test_texts) / sizeof(books_test_texts[0]); ++i)
    {
        const Books_TestTextTypeDef *fixture = &books_test_texts[i];
        const uint8_t *source = (const uint8_t *)fixture->Source;
        assert(strlen(fixture->Source) == fixture->End);
        for (uint32_t split = fixture->Start; split <= fixture->End; ++split)
        {
            Books_PageTypeDef page = {.Start = fixture->Start, .End = fixture->Start, .Encoding = fixture->Encoding};
            if (!books_page_feed(&page, &metrics, source + page.Start, split - (uint32_t)page.Start, false))
            {
                assert(books_page_feed(&page, &metrics, source + page.End, fixture->End - (uint32_t)page.End, true));
            }
            assert(page.End == fixture->NextPage && strcmp(page.Text, "ASCII\n第一章") == 0);
            page = (Books_PageTypeDef){.Start = page.End, .End = page.End, .Encoding = fixture->Encoding};
            assert(books_page_feed(&page, &metrics, source + page.Start, fixture->End - (uint32_t)page.Start, true));
            assert(page.End == fixture->End && strcmp(page.Text, "东港\nThe end.") == 0);
        }
    }
}

/** @brief 任一原文落点向前归到合法边界，跨块的尾字节不会被误认为起点。 */
static void test_restore_character_boundaries(void)
{
    const uint8_t utf8[] = {0, 1, 2, 3, 4, 5, 7, 10, 13, 16, 18, 21, 24, 26, 27, 28, 29, 30, 31, 32, 33, 34};
    const uint8_t gbk[] = {0, 1, 2, 3, 4, 5, 7, 9, 11, 13, 15, 17, 19, 21, 22, 23, 24, 25, 26, 27, 28, 29};
    for (unsigned i = 0; i < sizeof(books_test_texts) / sizeof(books_test_texts[0]); ++i)
    {
        const Books_TestTextTypeDef *fixture = &books_test_texts[i];
        const uint8_t *src = (const uint8_t *)fixture->Source + fixture->Start;
        const uint8_t *expected = fixture->Encoding == BOOKS_ENCODING_GBK ? gbk : utf8;
        uint32_t length = fixture->End - fixture->Start;
        for (uint32_t target = 0, index = 0; target <= length; ++target)
        {
            if (expected[index] < target && expected[index + 1] == target)
            {
                ++index;
            }
            assert(books_boundary(fixture->Encoding, src, length, target, true) == expected[index]);
        }
    }
    const uint8_t split_pair[] = {0x81, 'A', 'B'};
    assert(books_boundary(BOOKS_ENCODING_GBK, split_pair, 1, 1, false) == 0);
    assert(books_boundary(BOOKS_ENCODING_GBK, split_pair, 3, 1, true) == 0);
    assert(books_boundary(BOOKS_ENCODING_GBK, split_pair, 3, 2, true) == 2);
}

/** @brief 长 ASCII 开头不等待扫描，随后跨块章名正确显示，整段能顺翻逆翻。 */
static void test_equivalent_reader_books(void)
{
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    const uint32_t prefix = BOOKS_BLOCK_BYTES * 4U - 8U;
    for (unsigned i = 0; i < sizeof(books_test_texts) / sizeof(books_test_texts[0]); ++i)
    {
        const Books_TestTextTypeDef *fixture = &books_test_texts[i];
        static char book[BOOKS_BLOCK_BYTES * 4U + 64U];
        memcpy(book, fixture->Source, fixture->Start);
        memset(book + fixture->Start, 'a', prefix);
        strcpy(book + fixture->Start + prefix, fixture->Source + fixture->Start);
        content = book;
        file_size = prefix + fixture->End;
        bytes_read = 0;
        for (unsigned page = 0; page < prefix / 32U; ++page)
        {
            show_page(page == 0 ? SERVICE_GUI_INPUT_BOOK_SELECT : SERVICE_GUI_INPUT_BOOK_NEXT);
            assert(strcmp(text, "aaaaaaaaaaaaaaaa\naaaaaaaaaaaaaaaa") == 0);
            if (page == 0)
            {
                assert(bytes_read == BOOKS_BLOCK_BYTES);
            }
        }
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strcmp(text, "aaaaaaaaaaaaaaaa\naaaaaaaaASCII") == 0);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strcmp(text, "第一章\n东港") == 0);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strcmp(text, "The end.") == 0 && bytes_read == file_size);
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(strcmp(text, "第一章\n东港") == 0);
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(strcmp(text, "aaaaaaaaaaaaaaaa\naaaaaaaaASCII") == 0);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strcmp(text, "第一章\n东港") == 0);
        gui_books_step(&back);
        assert(books_foreground_step() == UINT32_MAX && !opened);
    }
}

/** @brief 共享字节先按后续证据判断，无额外证据时显示 UTF-8。 */
static void test_ambiguous_book(void)
{
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = "\xc2\xa9\r\n\xb5\xda\xd2\xbb\xd5\xc2";
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "漏\n第一章") == 0);
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);

    content = "\xc2\xa9";
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "©") == 0);
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);
}

/** @brief GBK 正文开头形似 UTF-8，第三个字节跨块时仍按有界样本识别。 */
static void test_gbk_utf8_prefix(void)
{
    const char opening[] =
        "\xe7\xb3\xba\xec\xb5\xc4\xcc\xec\xbf\xd5\xcf\xc2\xa3\xac"
        "\xb0\xd7\xb4\xac\xca\xbb\xcf\xf2\xb8\xdb\xbf\xda\xa1\xa3";
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = opening;
    file_size = sizeof(opening) - 1U;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "绯红的天空下，白\n船驶向港口。") == 0);
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);

    const uint32_t prefix = BOOKS_BLOCK_BYTES * 2U - 2U;
    char book[BOOKS_BLOCK_BYTES * 2U + sizeof(opening)];
    memset(book, 'a', prefix);
    memcpy(book + prefix, opening, sizeof(opening));
    content = book;
    file_size = prefix + sizeof(opening) - 1U;
    bytes_read = 0;

    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "aaaaaaaaaaaaaaaa\naaaaaaaaaaaaaaaa") == 0 && bytes_read == BOOKS_BLOCK_BYTES);
    for (unsigned page = 1; page < prefix / 32U; ++page)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strcmp(text, "aaaaaaaaaaaaaaaa\naaaaaaaaaaaaaaaa") == 0);
    }
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(text, "aaaaaaaaaaaaaaaa\naaaaaaaaaaaaaa绯") == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(text, "红的天空下，白船\n驶向港口。") == 0 && bytes_read == file_size);
    show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    assert(strcmp(text, "aaaaaaaaaaaaaaaa\naaaaaaaaaaaaaa绯") == 0);
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);
}

/** @brief 畸形 GBK 逐字节推进，书首裁空行后仍用 BOM 指定的 UTF-8。 */
static void test_decode_failures(void)
{
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = "\xb6\xab" "a\x81\r\n\xff\x81\x30\xb8\xdb\x81";
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "东a?\n??0港?") == 0);
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);

    char book[BOOKS_BLOCK_BYTES * 2U + 16U];
    memset(book, '\n', BOOKS_BLOCK_BYTES * 2U - 1U);
    memcpy(book, BOOKS_TEST_UTF8_BOM, 3);
    strcpy(book + BOOKS_BLOCK_BYTES * 2U - 1U, "\xb5\xda\r\nOK");
    content = book;
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "??\nOK") == 0);
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);
}

/**
 * @brief 核对整本长行的逐页可见文字，跨块的汉字和末页不得丢失，逆翻原路返回。
 */
static void test_turns(void)
{
    static char book[4100];
    for (size_t i = 0; i < 4095; ++i)
    {
        book[i] = 'a' + i % 26;
    }
    strcpy(book + 4095, "风");
    content = book;
    file_size = strlen(book);
    bytes_read = 0;
    for (unsigned i = 0; i < 128; i++)
    {
        show_page(i == 0 ? SERVICE_GUI_INPUT_BOOK_SELECT : SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strlen(text) == (i == 127 ? 32U : 33U) && text[16] == '\n');
        assert(memcmp(text, book + i * 32, 16) == 0);
        if (i == 127)
        {
            assert(memcmp(text + 17, book + i * 32 + 16, 15) == 0);
        }
        else
        {
            assert(memcmp(text + 17, book + i * 32 + 16, 16) == 0);
        }
    }
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(text, "风") == 0 && bytes_read == file_size);
    for (int i = 127; i >= 0; --i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(memcmp(text, book + i * 32, 16) == 0);
        assert(memcmp(text + 17, book + i * 32 + 16, i == 127 ? 15 : 16) == 0);
    }
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);
}

/**
 * @brief 50 MiB 模拟书跨多个分区，忙时连按保序，逆翻超过近期记录仍找回原页。
 */
static void test_checkpoint_replay(void)
{
    content = NULL;
    file_size = 50U * 1024U * 1024U;
    bytes_read = 0;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    for (unsigned i = 1; i < 31; i++)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    }
    const Service_GUI_InputTypeDef next = {SERVICE_GUI_INPUT_BOOK_NEXT, 0};
    const Service_GUI_InputTypeDef prev = {SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0};
    read_busy = true;
    gui_books_step(&next);
    assert(books_foreground_step() == 10);
    gui_books_step(&next);
    gui_books_step(&prev);
    read_busy = false;
    assert(books_foreground_step() == UINT32_MAX);
    for (unsigned i = 0; i < 3; i++)
    {
        gui_books_step(NULL);
        assert(text[0] == 'A' + (int)((i == 1 ? 32 : 31) * 32 % 26));
    }
    for (unsigned i = 32; i <= 340; ++i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    }
    assert(bytes_read == 11 * 1024);
    for (unsigned i = 340; i > 0; --i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        for (unsigned j = 0; j < 32; ++j)
        {
            assert(text[j < 16 ? j : j + 1] == 'A' + (int)(((i - 1) * 32 + j) % 26));
        }
    }
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);
}

/**
 * @brief 已满的首页应立即可读，不为确认末尾一连串空行而等待下一块或提交空白页。
 */
static void test_trailing_blank_lines(void)
{
    static char book[4097];
    memset(book, '\n', sizeof(book) - 1);
    memcpy(book, "First\nSecond\n", 13);
    content = book;
    file_size = sizeof(book) - 1;
    bytes_read = 0;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "First\nSecond") == 0 && bytes_read == BOOKS_BLOCK_BYTES);
    const Service_GUI_InputTypeDef next = {SERVICE_GUI_INPUT_BOOK_NEXT, 0};
    gui_books_step(&next);
    for (unsigned i = 0; i < 8; ++i)
    {
        books_foreground_step();
        gui_books_step(NULL);
        assert(strcmp(text, "First\nSecond") == 0);
    }
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);
}

/**
 * @brief 验证挂载、八层目录、超额、同名选择与换卡时序，并核对每次有效扫描只记录一条汇总。
 * @return 所有断言通过为零。
 */
int main(void)
{
    test_page();
    test_all_splits();
    freertos_stub_reset();
    books_boot_init();
    scan();
    assert(shelf.State == BOOKS_NO_CARD);
    sd = (Volume_StatusTypeDef){true, 1};
    files[0] = "Books/ignore.txt.bak";
    scan();
    assert(shelf.State == BOOKS_READY && shelf.Count == 0);
    assert(lock_env_log_count() == 1);
    assert(strcmp(lock_env_log_tag(0), "BOOKS") == 0);
    assert(strstr(lock_env_log_text(0), "count=0 overflow=0") != NULL);
    sd.Sequence += 2;
    for (size_t i = 0; i < 8; i++)
    {
        static char folders[8][64];
        snprintf(folders[i], sizeof(folders[i]), "%.*s", (int)(8 + 2 * i), "Books/a/b/c/d/e/f/g/h/");
        files[i] = folders[i];
    }
    files[8] = "Books/a/b/c/d/e/f/g/h/Novel.TxT";
    scan();
    assert(shelf.State == BOOKS_READY && shelf.Count == 1);
    assert(strcmp(shelf.Paths[0], files[8]) == 0);
    /* 以逆序放入同名的不同目录和编号文本，第 31 本比已入选的书都靠前。 */
    static char numbered[28][32];
    files[0] = "Books/Z/";
    files[1] = "Books/A/";
    files[2] = "Books/Z/Same.txt";
    files[3] = "Books/A/Same.txt";
    for (size_t i = 0; i < 28; ++i)
    {
        snprintf(numbered[i], sizeof(numbered[i]), "Books/T%02u.TXT", (unsigned)(28 - i));
        files[i + 4] = numbered[i];
    }
    sd.Sequence += 2;
    scan();
    assert(shelf.Count == 30 && !shelf.Overflow);
    assert(strcmp(shelf.Paths[0], "Books/A/Same.txt") == 0);
    assert(strcmp(shelf.Paths[1], "Books/Z/Same.txt") == 0);
    assert(strcmp(shelf.Paths[29], "Books/T28.TXT") == 0);
    Books_SelectionTypeDef request = {.VolumeSequence = sd.Sequence};
    Books_ResultTypeDef result;
    uint32_t result_seen = 0;
    for (unsigned i = 0; i < 2; ++i)
    {
        request.Serial++;
        strcpy(request.Path, shelf.Paths[i]);
        assert(ui_cell_try_write(&books_selection_cell, &request));
        assert(wakes == i + 1);
        assert(books_foreground_step() == UINT32_MAX);
        assert(ui_cell_read_if_changed(&books_result_cell, &result, &result_seen));
        assert(result.Serial == request.Serial && result.Available == (i == 1));
    }
    assert(bytes_read == 1024);
    assert(strstr(lock_env_log_text(lock_env_log_count() - 1), "Open bytes=1024 ms=") != NULL);
    /* 后续块允许跳过中间原文，无重开、无首块日志，取消后释放。 */
    unsigned logs = lock_env_log_count();
    request.Offset = 12000U;
    request.Revision++;
    assert(ui_cell_try_write(&books_selection_cell, &request));
    assert(books_foreground_step() == UINT32_MAX && opened);
    assert(ui_cell_read_if_changed(&books_result_cell, &result, &result_seen));
    assert(result.Offset == 12000 && result.Revision == request.Revision && offset == 13024);
    assert(lock_env_log_count() == logs);
    request.Path[0] = 0;
    assert(ui_cell_try_write(&books_selection_cell, &request));
    assert(books_foreground_step() == UINT32_MAX && !opened);
    strcpy(request.Path, shelf.Paths[1]);
    gui_books_init();
    gui_books_step(NULL);
    const Service_GUI_InputTypeDef valid = {SERVICE_GUI_INPUT_BOOK_SELECT, 1};
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = "\xef\xbb\xbf海上来信\r\nA blue boat.";
    file_size = strlen(content);
    short_read = 5; /* BOM 后的第一个汉字还差一字节。 */
    gui_books_step(&valid);
    assert(visible == SERVICE_GUI_READER_OPENING && !opened);
    assert(books_foreground_step() == 0 && opened);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_TEXT && strcmp(text, "海上来信\nA blue boat.") == 0);
    gui_books_step(&back);
    assert(visible == SERVICE_GUI_READER_CLOSED);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    /* 已到格子但尚未显示的甲书不能在切换到乙书的那一圈闪现。 */
    short_read = 0;
    const Service_GUI_InputTypeDef missing = {SERVICE_GUI_INPUT_BOOK_SELECT, 0};
    gui_books_step(&valid);
    assert(books_foreground_step() == UINT32_MAX);
    gui_books_step(&missing);
    assert(visible == SERVICE_GUI_READER_OPENING && text[0] == 0);
    assert(books_foreground_step() == UINT32_MAX);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_ERROR);
    gui_books_step(&back);

    /* 槽位忙时可以直接返回，清理重试不丢失其间的下一次选择。 */
    read_busy = true;
    gui_books_step(&valid);
    assert(books_foreground_step() == 10 && opened);
    gui_books_step(&back);
    close_busy = true;
    assert(books_foreground_step() == 10 && opened);
    read_busy = close_busy = false;
    gui_books_step(&valid);
    file_size = 0;
    assert(books_foreground_step() == 0 && !opened);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_EMPTY);
    gui_books_step(&back);
    file_size = 3;
    /* 只有 BOM 也没有可显示的正文。 */
    gui_books_step(&valid);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_EMPTY);
    gui_books_step(&back);
    read_error = true;
    gui_books_step(&valid);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_ERROR);
    gui_books_step(&back);

    /* 空行跨过首块，不能把余下的内容误判为空书。 */
    read_error = false;
    char preface[2060];
    memset(preface, '\n', 2046);
    memcpy(preface, "\xef\xbb\xbf", 3);
    strcpy(preface + 2046, "东港");
    content = preface;
    file_size = strlen(preface);
    gui_books_step(&valid);
    assert(books_foreground_step() == 0 && opened);
    assert(books_foreground_step() == 0 && opened);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_TEXT && strcmp(text, "东港") == 0);
    gui_books_step(&back);

    /* 跨原文块的 UTF-8 残字不能送入 LVGL。 */
    char long_line[1027];
    memset(long_line, 'A', 1023);
    strcpy(long_line + 1023, "风");
    content = long_line;
    file_size = strlen(content);
    gui_books_step(&valid);
    assert(books_foreground_step() == UINT32_MAX && opened);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_TEXT && strcmp(text, "AAAAAAAAAAAAAAAA\nAAAAAAAAAAAAAAAA") == 0);
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);
    content = "风\xed\xa0\x80" "A\xf0";
    file_size = strlen(content);
    gui_books_step(&valid);
    assert(books_foreground_step() == UINT32_MAX);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_TEXT && strcmp(text, "风???A?") == 0);
    gui_books_step(&back);
    test_turns();
    test_equivalent_text_pages();
    test_restore_character_boundaries();
    test_equivalent_reader_books();
    test_ambiguous_book();
    test_gbk_utf8_prefix();
    test_decode_failures();
    test_checkpoint_replay();
    test_trailing_blank_lines();
    test_removal_before_first_frame();
    test_remount_during_open();
    test_removal_during_font_load();
    test_removal_during_scan();
    test_remount_with_late_block();
    assert(ui_cell_read_if_changed(&books_result_cell, &result, &result_seen));
    lock_env_log_reset();
    files[32] = "Books/A/First.tXt";
    sd.Sequence += 2;
    scan();
    assert(shelf.Count == 30 && shelf.Overflow);
    assert(lock_env_log_count() == 1);
    assert(strstr(lock_env_log_text(0), "count=30 overflow=1") != NULL);
    assert(strcmp(shelf.Paths[0], "Books/A/First.tXt") == 0);
    assert(strcmp(shelf.Paths[29], "Books/T27.TXT") == 0);
    request.Serial++;
    assert(ui_cell_try_write(&books_selection_cell, &request));
    assert(books_foreground_step() == UINT32_MAX);
    assert(!ui_cell_changed(&books_result_cell, result_seen));
    /* 关闭调用中快速换卡，不能发布前一张卡的结果。 */
    sd.Sequence += 2;
    open_status = SERVICE_BUSY;
    assert(books_background_step() == 10);
    open_status = SERVICE_OK;
    change_card = true;
    scan();
    assert(shelf.Count == 1 && strcmp(shelf.Paths[0], "Books/New.txt") == 0);
    assert(lock_env_log_count() == 2);
    sd.Sequence += 2;
    open_status = SERVICE_NOT_FOUND;
    scan();
    assert(shelf.State == BOOKS_MISSING && shelf.Count == 0);
    sd.Sequence += 2;
    open_status = SERVICE_OK;
    read_status = SERVICE_NO_MEDIA;
    scan();
    assert(shelf.State == BOOKS_READ_ERROR && shelf.Count == 0);
    sd.Sequence++;
    sd.Mounted = false;
    scan();
    assert(shelf.State == BOOKS_NO_CARD && shelf.Count == 0);
    return 0;
}
