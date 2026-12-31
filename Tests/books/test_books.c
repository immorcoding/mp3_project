/**
 * @file test_books.c
 * @brief 用假 SD 目录和卷事件驱动真实应用步骤，从 GUI 使用的格子观察完整书架与选书。
 */
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/gui/gui_books.h"
#include "APP/apps/books/gui/gui_resume.h"
#include "APP/apps/books/books_resume.h"
#include "APP/apps/books/books_page.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_directory.h"
#include "Service/filesystem/filesystem_file.h"
#include "Tests/stubs/books_flash/books_flash.h"
#include "Tests/stubs/freertos/freertos_stub.h"
#include "Tests/stubs/lock_env/lock_env_stub.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static Volume_StatusTypeDef sd;
static Volume_StatusTypeDef flash;
static bool two_books;
static const char *files[64];
static size_t cursor;
static char parent[256];
static unsigned calls;
static Books_ShelfTypeDef shelf;
static uint32_t seen;
static bool change_card;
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
static unsigned warnings;
static unsigned painted;

/**
 * @brief 保存故障提示的显示次数。
 * @param[in] message 可见文本，空指针表示收起。
 * @return 成功。
 */
Service_StatusTypeDef Service_GUI_ReadingNotice(const char *message)
{
    warnings += message != NULL;
    return SERVICE_OK;
}

/**
 * @brief 只记录应用送给渲染器的可见内容。
 * @param[in] state 阅读状态。
 * @param[in] body 正文或 NULL。
 * @return 同步接收成功。
 */
Service_StatusTypeDef Service_GUI_ReaderApply(Service_GUI_ReaderStateTypeDef state, const char *body)
{
    visible = state;
    painted += state == SERVICE_GUI_READER_TEXT;
    strcpy(text, state == SERVICE_GUI_READER_TEXT ? body : "");
    return SERVICE_OK;
}

/**
 * @brief 书架由模拟器验证，主机仅接收应用的显示提交。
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
    return SERVICE_OK;
}

/**
 * @brief 读写假机内盘，前台按样本决定同名书能否打开。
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
    if (volume == SERVICE_FILESYSTEM_VOLUME_FLASH)
    {
        return books_flash_open(path, mode, file);
    }
    assert(volume == SERVICE_FILESYSTEM_VOLUME_SD && mode == SERVICE_FILESYSTEM_FILE_MODE_READ);
    assert(!opened);
    if ((strcmp(path, "Books/Z/Same.txt") != 0) && (!two_books || strcmp(path, "Books/A/Same.txt") != 0))
    {
        return SERVICE_NOT_FOUND;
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
    if (file.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_seek(target);
    }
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
    if (file.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_read(buffer, requested, transferred);
    }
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
    if (file.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_close();
    }
    assert(opened && file.Token == sd.Sequence);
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
 * @brief 卷事件替身，以独立的状态模拟 SD 和延后启动的机内盘。
 * @param[in] volume 被查询卷。
 * @return 当前假卷状态。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    return volume == VOLUME_ID_SD ? sd : flash;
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
    if (volume == SERVICE_FILESYSTEM_VOLUME_FLASH)
    {
        return books_flash_root(path, directory);
    }
    calls++;
    assert(volume == SERVICE_FILESYSTEM_VOLUME_SD);
    assert(strcmp(path, "Books") == 0 || strncmp(path, "Books/", 6) == 0);
    assert(parent[0] == 0);
    if (open_status != SERVICE_OK)
    {
        return open_status;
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
    if (directory.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_next(entry);
    }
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
 * @return 成功或换卡失效。
 */
Service_StatusTypeDef Service_Filesystem_CloseDirectory(Service_Filesystem_DirectoryHandleTypeDef directory)
{
    if (directory.Token == BOOKS_FLASH_TOKEN)
    {
        return SERVICE_OK;
    }
    calls++;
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
 * @brief 模拟 GUI 每一圈只下发一次操作，真实前后台推进到结果可见。
 * @param[in] command 本轮首圈命令。
 * @param[in] index 原始书架下标。
 */
static void interact(Service_GUI_InputCommandTypeDef command, uint16_t index)
{
    const Service_GUI_InputTypeDef action = {command, index};
    gui_books_step(&action);
    for (unsigned i = 0; i < 80; ++i)
    {
        books_background_step();
        books_foreground_step();
        gui_books_step(NULL);
    }
}

/**
 * @brief 模拟重启，仅保留两卷文件内容。两本同名书即使内容相同也各有自己的页首。
 */
static void restart_reader(void)
{
    opened = false;
    parent[0] = 0;
    books_boot_init();
    gui_books_init();
    interact(SERVICE_GUI_INPUT_NONE, 0);
}

/**
 * @brief 验证停稳前立即返回、交替阅读、原样换卡和重启保留原文位置。
 */
static void test_resume(void)
{
    content = NULL;
    file_size = 100;
    two_books = true;
    read_status = SERVICE_OK;
    files[0] = "Books/A/";
    files[1] = "Books/A/Same.txt";
    files[2] = "Books/Z/";
    files[3] = "Books/Z/Same.txt";
    files[4] = NULL;
    sd = (Volume_StatusTypeDef){true, 101};
    flash = (Volume_StatusTypeDef){true, 1};
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'A');
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    assert(text[0] == 'G');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'A');
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    assert(text[0] == 'M');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    sd.Sequence += 2;
    restart_reader();
    uint64_t offset_a, offset_b, size, first_order, second_order;
    assert(gui_resume_position(0, &offset_a, &size, &first_order));
    assert(gui_resume_position(1, &offset_b, &size, &second_order));
    assert(size == 100 && offset_a == 32 && offset_b == 64 && first_order < second_order);
    painted = 0;
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(painted == 1);
    assert(text[0] == 'G');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'M');
}

/**
 * @brief 百字节短书覆盖停稳合并、未提交掉电、短写、同步失败与关闭失败。
 */
static void test_save_faults(void)
{
    unsigned writes = books_flash.Writes;
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    assert(text[0] == 'S' && books_flash.Writes == writes);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'M');
    for (unsigned fault = 0; fault < 2; ++fault)
    {
        interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
        unsigned before = warnings;
        books_flash.ShortWrite = fault == 0;
        books_flash.SyncError = fault == 1;
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        assert(warnings > before);
        books_flash.ShortWrite = false;
        books_flash.SyncError = false;
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        assert(text[0] == 'M');
    }
    interact(SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0);
    assert(text[0] == 'G');
    interact(SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0);
    assert(text[0] == 'A');
    writes = books_flash.Writes;
    freertos_stub_set_tick(1499);
    interact(SERVICE_GUI_INPUT_NONE, 0);
    assert(books_flash.Writes == writes);
    freertos_stub_set_tick(1500);
    interact(SERVICE_GUI_INPUT_NONE, 0);
    assert(books_flash.Writes == writes + 1);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'A');
    unsigned before = warnings;
    books_flash.CloseError = true;
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(warnings > before);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'G');
}

/**
 * @brief 长度或首尾变化时从头开始，离架和原样换卡后旧记录仍可恢复。
 */
static void test_identity(void)
{
    static char book[900];
    for (unsigned i = 0; i < sizeof(book); ++i)
    {
        book[i] = (char)('a' + i % 26);
    }
    content = book;
    file_size = sizeof(book);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'a');
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    for (unsigned i = 0; i < 3; ++i)
    {
        if (i < 2)
        {
            book[i == 0 ? 0 : 899] ^= 32;
        }
        else
        {
            --file_size;
        }
        sd.Sequence += 2;
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
        assert(text[0] == book[0]);
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        if (i < 2)
        {
            book[i == 0 ? 0 : 899] ^= 32;
        }
        else
        {
            ++file_size;
        }
    }
    sd.Mounted = false;
    ++sd.Sequence;
    interact(SERVICE_GUI_INPUT_NONE, 0);
    sd.Mounted = true;
    ++sd.Sequence;
    interact(SERVICE_GUI_INPUT_NONE, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'g');
}

/**
 * @brief 未挂载时设置单个字段、立即退出并继续读另一本。恢复时保留另一项原有偏好与用户新位置。
 */
static void test_late_mount(void)
{
    uint8_t pixels;
    bool night;
    gui_resume_set_preferences(20, true, BOOKS_PREF_SIZE | BOOKS_PREF_NIGHT);
    interact(SERVICE_GUI_INPUT_NONE, 0);
    unsigned opens = books_flash.Opens;
    flash = (Volume_StatusTypeDef){false, 0};
    restart_reader();
    assert(!gui_resume_preferences(&pixels, &night));
    gui_resume_set_preferences(14, false, BOOKS_PREF_SIZE);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    assert(text[0] == 'm');
    freertos_stub_set_tick(18000);
    interact(SERVICE_GUI_INPUT_NONE, 0);
    assert(books_flash.Opens == opens);
    books_flash.Busy = true;
    flash = (Volume_StatusTypeDef){true, 2};
    interact(SERVICE_GUI_INPUT_NONE, 0);
    assert(text[0] == 'm');
    books_flash.Busy = false;
    interact(SERVICE_GUI_INPUT_NONE, 0);
    assert(text[0] == 'm');
    restart_reader();
    assert(gui_resume_preferences(&pixels, &night) && pixels == 14 && night);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'g');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'm');
}

/**
 * @brief 验证 CRC 正确但越过文件末尾的记录也不能恢复，仍回到上一完整位置。
 */
static void test_invalid_offset(void)
{
    memset(&books_flash, 0, sizeof(books_flash));
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(books_flash.Files[1].Length == 512);
    books_flash.ReadError = true;
    unsigned writes = books_flash.Writes;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'g');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(books_flash.Writes == writes);
    books_flash.ReadError = false;
    uint8_t *slot = books_flash.Files[1].Data;
    memcpy(slot + 16, slot + 24, 8);
    assert(books_crc32((const uint8_t *)"123456789", 9) == 0xcbf43926U);
    uint32_t crc = books_crc32(slot, 508);
    for (unsigned i = 0; i < 4; ++i)
    {
        slot[508 + i] = (uint8_t)(crc >> (8 * i));
    }
    unsigned before = warnings;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'g' && warnings > before);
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
    test_checkpoint_replay();
    test_trailing_blank_lines();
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
    test_resume();
    test_save_faults();
    test_identity();
    test_late_mount();
    test_invalid_offset();
    return 0;
}
