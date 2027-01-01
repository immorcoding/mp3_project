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
#include "Tests/books/text_samples.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Volume_StatusTypeDef sd;
static Volume_StatusTypeDef flash;
static bool two_books;
static char card_chapter[256];
static uint16_t card_progress;
static char first_folder[SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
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
static unsigned opened;
static unsigned positions[2];
static bool read_busy;
static bool close_busy;
static bool read_error;
static uint64_t file_size = 50U * 1024U * 1024U;
static unsigned offset;
static const char *content;
static FILE *book_stream;
static unsigned short_read;
static Service_GUI_ReaderStateTypeDef visible;
static char text[BOOKS_PAGE_BYTES];
static char heading[BOOKS_PAGE_BYTES];
static unsigned font_size;
static char shelf_message[96];
static uint16_t shown;
static unsigned warnings;
static unsigned painted;
static uint8_t active_pixels;
static uint8_t missing_pixels;
static bool resize_screen;
static bool books_visible = true;
static bool active_night;
static Service_GUI_ReaderNavigationTypeDef navigation;

/**
 * @brief 用切页或锁屏控制 Books 是否可见。
 * @return 书架或正文位于前台时为真。
 */
bool Service_GUI_BooksVisible(void)
{
    return books_visible;
}

/**
 * @brief 接收应用交给阅读层的已提交位置和只读目录回调。
 * @param[in] state 最近一次显示的导航数据。
 * @return 替身接受有效状态。
 */
Service_StatusTypeDef Service_GUI_ReaderNavigation(const Service_GUI_ReaderNavigationTypeDef *state)
{
    navigation = *state;
    return SERVICE_OK;
}

/**
 * @brief 记录用户看到的阅读主题。
 * @param[in] night 是否为夜间。
 * @return 假屏始终就绪。
 */
Service_StatusTypeDef Service_GUI_ReaderNight(bool night)
{
    active_night = night;
    return SERVICE_OK;
}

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
    heading[0] = 0;
    visible = state;
    painted += state == SERVICE_GUI_READER_TEXT;
    strcpy(text, state == SERVICE_GUI_READER_TEXT ? body : "");
    return SERVICE_OK;
}

/**
 * @brief 记录单独居中的章名与其下方的正文，确认标题没有占满屏幕。
 * @param[in] title 已断行标题。
 * @param[in] rows 标题占用的行数。
 * @param[in] body 接排正文。
 * @return 接收成功。
 */
Service_StatusTypeDef Service_GUI_ReaderOpening(const char *title, uint16_t rows, const char *body)
{
    assert(rows > 0 && rows < (font_size ? (295U / (font_size + 10U)) : 2U));
    visible = SERVICE_GUI_READER_TEXT;
    strcpy(heading, title);
    strcpy(text, body);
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
    strcpy(card_chapter, count && items[0].Chapter ? items[0].Chapter : "");
    card_progress = count ? items[0].Progress : 0;
    strcpy(first_folder, count && items[0].Folder ? items[0].Folder : "");
    strcpy(shelf_message, message);
    return SERVICE_OK;
}

/**
 * @brief 读写假机内盘，前台按样本决定同名书能否打开。
 * @param[in] volume 目标卷。
 * @param[in] path 相对路径。
 * @param[in] mode 打开模式。
 * @param[out] file 成功时占用正文或预取槽。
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
    assert(opened != 3);
    if ((strcmp(path, "Books/Z/Same.txt") != 0) && (!two_books || strcmp(path, "Books/A/Same.txt") != 0))
    {
        return SERVICE_NOT_FOUND;
    }
    if (remount_on_open)
    {
        /* 请求按旧卷发出，等过卷闸才在新卡上打开了同一路径。 */
        sd.Sequence += 2;
        remount_on_open = false;
    }
    unsigned slot = opened & 1U;
    file->Token = 2U * sd.Sequence + slot;
    opened |= 1U << slot;
    positions[slot] = 0;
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
    assert((opened & (1U << (file.Token & 1U))) && file.Token / 2U == sd.Sequence);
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
    assert((opened & (1U << (file.Token & 1U))) && file.Token / 2U == sd.Sequence && target <= file_size);
    positions[file.Token & 1U] = (unsigned)target;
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
    assert((opened & (1U << (file.Token & 1U))) && file.Token / 2U == sd.Sequence);
    if (read_busy || read_error)
    {
        return read_busy ? SERVICE_BUSY : SERVICE_ERROR;
    }
    offset = positions[file.Token & 1U];
    assert(requested > 0 && requested <= 4096 && requested + offset <= file_size);
    if (book_stream != NULL)
    {
        assert(fseek(book_stream, (long)offset, SEEK_SET) == 0);
        assert(fread(buffer, 1, requested, book_stream) == requested);
    }
    else if (content == NULL)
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
    positions[file.Token & 1U] = offset;
    bytes_read += requested;
    *transferred = requested;
    return SERVICE_OK;
}

/**
 * @brief 释放指定的假卡文件槽。
 * @param[in] file 当前文件令牌。
 * @return 成功或注入的关闭忙。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    if (file.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_close();
    }
    if (file.Token / 2U != sd.Sequence)
    {
        opened &= ~(1U << (file.Token & 1U));
        return SERVICE_INVALID_HANDLE;
    }
    assert(opened & (1U << (file.Token & 1U)));
    if (close_busy)
    {
        return SERVICE_BUSY;
    }
    opened &= ~(1U << (file.Token & 1U));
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
 * @return 成功、换卡失效或关闭失败且仍占槽。
 */
Service_StatusTypeDef Service_Filesystem_CloseDirectory(Service_Filesystem_DirectoryHandleTypeDef directory)
{
    if (directory.Token == BOOKS_FLASH_TOKEN)
    {
        ++books_flash.Calls;
        return SERVICE_OK;
    }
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
    if (font_size)
    {
        return cp < 128 ? font_size / 2U : font_size;
    }
    if (cp == 'A' && next == 'V')
    {
        return 1;
    }
    return cp < 128 ? 2 : 4;
}

/**
 * @brief 默认假屏可容两行，每行十六个半角字。换档样本使用按模拟字号缩放的可见行数。
 * @param[in,out] pixels 所选档位。变字号用例按模拟像素计算行宽。
 * @param[out] metrics 可见范围及字宽。
 * @return 字库可用。
 */
Service_StatusTypeDef Service_GUI_ReaderMeasure(uint8_t *pixels, Service_GUI_ReaderMetricsTypeDef *metrics)
{
    if (remove_on_measure)
    {
        remove_on_measure = false;
        opened = false;
        sd.Mounted = false;
        sd.Sequence++;
    }
    if (*pixels == missing_pixels)
    {
        *pixels = active_pixels ? active_pixels : 16;
    }
    active_pixels = *pixels;
    if (resize_screen)
    {
        font_size = *pixels;
    }
    *metrics = font_size ? (Service_GUI_ReaderMetricsTypeDef){208, 295U / (font_size + 10U), glyph_width} :
                          (Service_GUI_ReaderMetricsTypeDef){32, 2, glyph_width};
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
    heading[0] = text[0] = 0;
    gui_books_step(&action);
    for (unsigned i = 0; i < 300 && text[0] == 0 && heading[0] == 0; i++)
    {
        books_foreground_step();
        gui_books_step(NULL);
    }
    assert(visible == SERVICE_GUI_READER_TEXT && (text[0] != 0 || heading[0] != 0));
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

/**
 * @brief 首屏之后的预取等待卷闸时换卡，新令牌只能关闭。旧书两份令牌释放后重新选择，按新卡 GBK 正确分章。
 */
static void test_remount_during_prefetch_open(void)
{
    static char old[4100];
    memset(old, 'a', sizeof(old) - 1U);
    memcpy(old, "序章\n", sizeof("序章\n") - 1U);
    content = old;
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(opened == 1 && !strcmp(heading, "序章") && text[0] == 'a');
    unsigned before = bytes_read;
    remount_on_open = true;
    close_busy = true;
    assert(books_foreground_step() == 10 && opened == 3);
    assert(bytes_read == before);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && !shown && strstr(shelf_message, "Scanning"));
    assert(books_foreground_step() == 10 && bytes_read == before);
    close_busy = false;
    assert(books_foreground_step() == UINT32_MAX && !opened);
    scan();
    gui_books_step(NULL);
    assert(shown == 30 && bytes_read == before);

    content = "\xb5\xda\xb6\xfe\xd5\xc2\r\n\xb6\xab\xb8\xdb"; /* GBK 第二章、东港。 */
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(!strcmp(heading, "第二章") && !strcmp(text, "东港"));
    books_foreground_step();
    books_background_step();
    gui_books_step(NULL);
    assert(!strcmp(heading, "第二章") && !strcmp(text, "东港"));
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    gui_books_step(&back);
    assert(books_foreground_step() == UINT32_MAX && !opened);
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
        assert(!strcmp(heading, "第一章") && !strcmp(text, "东港"));
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strcmp(text, "The end.") == 0 && bytes_read == file_size);
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(!strcmp(heading, "第一章") && !strcmp(text, "东港"));
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(strcmp(text, "aaaaaaaaaaaaaaaa\naaaaaaaaASCII") == 0);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(!strcmp(heading, "第一章") && !strcmp(text, "东港"));
        gui_books_step(&back);
        assert(books_foreground_step() == UINT32_MAX && !opened);
    }
}

/**
 * @brief 未确定编码的首屏先读。预取边界切开章名时，后台按同一编码识别，GUI 仍用原文字节接排和逆翻。
 */
static void test_index_after_ascii(void)
{
    static char book[BOOKS_PREFETCH_BYTES + 64U];
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    for (unsigned i = 0; i < sizeof(books_test_texts) / sizeof(books_test_texts[0]); ++i)
    {
        const Books_TestTextTypeDef *fixture = &books_test_texts[i];
        uint32_t prefix = BOOKS_PREFETCH_BYTES - 8U - fixture->Start;
        memcpy(book, fixture->Source, fixture->Start);
        memset(book + fixture->Start, 'a', prefix);
        strcpy(book + fixture->Start + prefix, fixture->Source + fixture->Start);
        content = book;
        file_size = strlen(book);
        /* 同一路径替换编码样本，模拟读卡器换卡，清除本轮尚未保存的页首。 */
        sd.Sequence += 2;
        scan();
        gui_books_step(NULL);
        bytes_read = 0;
        show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
        assert(bytes_read == BOOKS_BLOCK_BYTES);
        for (unsigned j = 0; j < 2; ++j)
        {
            books_foreground_step();
            books_background_step();
            gui_books_step(NULL);
        }
        for (unsigned j = 1; j < 128; ++j)
        {
            show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        }
        assert(strstr(text, "ASCII") && !heading[0]);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(!strcmp(heading, "第一章") && !strcmp(text, "东港"));
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(!heading[0] && !strcmp(text, "The end."));
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(!strcmp(heading, "第一章") && !strcmp(text, "东港"));
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(strstr(text, "ASCII") && !heading[0]);
        gui_books_step(&back);
        books_foreground_step();
        assert(!opened);
    }
}

/** @brief 共享字节先按后续证据判断，无额外证据时显示 UTF-8。 */
static void test_ambiguous_book(void)
{
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = "\xc2\xa9\r\n\xb5\xda\xd2\xbb\xd5\xc2";
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(strcmp(text, "漏") == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(!strcmp(heading, "第一章") && !text[0]);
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
 * @brief 轮转真实后台、前台与 GUI 步骤，不推进假时钟；适用于分步定位和长索引。
 * @param[in] steps 允许推进的轮数。
 */
static void reader_steps(unsigned steps)
{
    for (unsigned i = 0; i < steps; ++i)
    {
        unsigned before = books_flash.Calls;
        books_background_step();
        assert(books_flash.Calls - before <= 1);
        books_foreground_step();
        gui_books_step(NULL);
    }
}

/**
 * @brief 模拟 GUI 每一圈只下发一次操作，真实前后台推进到结果可见。
 * @param[in] command 本轮首圈命令。
 * @param[in] index 随命令给出的书架下标、章号、全书千分比或偏好值。
 */
static void interact(Service_GUI_InputCommandTypeDef command, uint16_t index)
{
    const Service_GUI_InputTypeDef action = {command, index};
    gui_books_step(&action);
    reader_steps(80);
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
 * @brief 从第二页换四档，逆翻再前进仍从同一原文开始，重启保留字号和每书原文位置。
 */
static void test_reader_size(void)
{
    memset(&books_flash, 0, sizeof(books_flash));
    static char sample[4097];
    memset(sample, 'a', sizeof(sample) - 1U);
    memcpy(sample + 286, "Start-here", 10);
    content = sample;
    file_size = strlen(sample);
    resize_screen = true;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(active_pixels == 16 && !active_night);
    unsigned frames = painted;
    interact(SERVICE_GUI_INPUT_BOOK_NIGHT, 1);
    assert(active_night && painted == frames);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    char original[BOOKS_PAGE_BYTES];
    strcpy(original, text);
    assert(strncmp(original, "Start-here", 10) == 0);
    const uint8_t sizes[] = {20, 14, 18, 16, 20};
    for (unsigned i = 0; i < sizeof(sizes); ++i)
    {
        interact(SERVICE_GUI_INPUT_BOOK_SIZE, sizes[i]);
        assert(active_pixels == sizes[i] && strncmp(text, original, 20) == 0);
        assert((strcmp(text, original) == 0) == (sizes[i] == 16));
        char resized[BOOKS_PAGE_BYTES];
        strcpy(resized, text);
        interact(SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0);
        assert(strcmp(text, resized) != 0);
        interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
        assert(strcmp(text, resized) == 0);
    }
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(active_pixels == 20 && strncmp(text, original, 20) != 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(active_night && active_pixels == 20 && strncmp(text, original, 20) == 0);
    uint64_t offset, size, order;
    assert(gui_resume_position(0, &offset, &size, &order) && offset == 286);
    missing_pixels = 18;
    unsigned before = warnings;
    unsigned writes = books_flash.Writes;
    interact(SERVICE_GUI_INPUT_BOOK_SIZE, 18);
    assert(active_pixels == 20 && warnings > before && books_flash.Writes == writes);
    assert(strncmp(text, original, 20) == 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    missing_pixels = 20;
    active_pixels = 0;
    before = warnings;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(active_pixels == 16 && active_night && warnings > before && strcmp(text, original) == 0);
    interact(SERVICE_GUI_INPUT_BOOK_NIGHT, 0);
    assert(active_pixels == 16 && !active_night && strcmp(text, original) == 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    missing_pixels = 0;
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(active_pixels == 20 && !active_night);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(active_pixels == 20 && !active_night && strncmp(text, original, 20) == 0);
    resize_screen = false;
    font_size = 0;
}

/**
 * @brief 旧进度晚于首屏。书首逆翻或仅按滑块后调字号，目录到达及重启仍从旧页开始。
 */
static void test_resume_after_idle_gesture(void)
{
    content = NULL;
    file_size = 50000;
    resize_screen = true;
    for (unsigned i = 0; i < 2; ++i)
    {
        memset(&books_flash, 0, sizeof(books_flash));
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        interact(SERVICE_GUI_INPUT_BOOK_SEEK, 500);
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        uint64_t old, size, order;
        assert(gui_resume_position(1, &old, &size, &order) && old > 24000);
        flash.Mounted = false;
        restart_reader();
        gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_SELECT, 1});
        reader_steps(i ? 80 : 1);
        assert(text[0] == 'A');
        Service_GUI_InputCommandTypeDef command = i ? SERVICE_GUI_INPUT_BOOK_SEEK_PRESS : SERVICE_GUI_INPUT_BOOK_PREVIOUS;
        gui_books_step(&(Service_GUI_InputTypeDef){command, 0});
        gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_SIZE, 20});
        flash.Mounted = true;
        reader_steps(100);
        assert(text[0] == 'A' + (int)(old % 26));
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        uint64_t restored;
        assert(gui_resume_position(1, &restored, &size, &order) && restored == old);
    }
    resize_screen = false;
    font_size = 0;
}

/**
 * @brief 首次身份取样失败后，本书翻页停稳或正常退出都能在本次会话重试。长期故障不反复告警。
 */
static void test_retry_sample(void)
{
    file_size = 50000;
    for (unsigned i = 0; i < 2; ++i)
    {
        memset(&books_flash, 0, sizeof(books_flash));
        restart_reader();
        gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_SELECT, 1});
        reader_steps(1);
        unsigned before = warnings;
        read_error = true;
        reader_steps(100);
        assert(warnings == before + 1U && !books_flash.Writes);
        read_error = false;
        interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
        assert(text[0] == 'G');
        if (i)
        {
            interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        }
        else
        {
            freertos_stub_set_tick(xTaskGetTickCount() + 2000U);
            reader_steps(80);
        }
        assert(books_flash.Writes == 1);
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        assert(text[0] == 'G');
    }
}

/**
 * @brief 长 ASCII 前缀换字号后逆翻不会把截页当书尾，深跳与重启都要保留 GBK 原文。
 */
static void test_gbk_after_reflow(void)
{
    static char book[40001];
    memset(book, 'a', 8192);
    for (unsigned i = 8192; i < 40000; i += 4)
    {
        memcpy(book + i, "\xb6\xab\xb8\xdb", 4);
    }
    content = book;
    file_size = 40000;
    resize_screen = true;
    memset(&books_flash, 0, sizeof(books_flash));
    restart_reader();
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_SELECT, 1});
    reader_steps(1);
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_NEXT, 0});
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_SIZE, 20});
    interact(SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SEEK, 600);
    assert(!strchr(text, '?') && strstr(text, "东港东港"));
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(!strchr(text, '?') && strstr(text, "东港东港"));
    resize_screen = false;
    font_size = 0;
}

/**
 * @brief 目录尚未完成时深跳并连续跨过最初落点。目录交付后应在附近回放，不能再从头排数千页。
 */
static void test_reverse_during_index(void)
{
    static char book[1024U * 1024U];
    memset(book, 'a', sizeof(book));
    memcpy(book, "\xef\xbb\xbf", 3);
    content = book;
    file_size = sizeof(book);
    memset(&books_flash, 0, sizeof(books_flash));
    resize_screen = true;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_SEEK, 900);
    assert(navigation.Progress >= 899 && !strcmp(navigation.Status, "Indexing..."));
    unsigned frames = painted;
    for (unsigned i = 0; i < 8; ++i)
    {
        gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0});
        reader_steps(5);
    }
    reader_steps(600);
    assert(painted >= frames + 8 && navigation.Progress >= 896 && navigation.Progress < 900);
    resize_screen = false;
    font_size = 0;
}

/** @brief 50 MiB 无章书跳到九成后停调后台。仅前台和 GUI 仍能连续逆翻并逐页原路返回。 */
static void test_reverse_without_index(void)
{
    static char book[50U * 1024U * 1024U];
    static char pages[300][BOOKS_PAGE_BYTES];
    memcpy(book, "\xef\xbb\xbf", 3);
    for (unsigned i = 3; i < sizeof(book); ++i)
    {
        static const char pattern[] = "东港XYZ";
        book[i] = pattern[(i - 3) % (sizeof(pattern) - 1U)];
    }
    content = book;
    file_size = sizeof(book);
    memset(&books_flash, 0, sizeof(books_flash));
    resize_screen = true;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_SEEK, 900});
    reader_steps(400);
    assert(navigation.Progress >= 899 && !strcmp(navigation.Status, "Indexing..."));
    for (unsigned i = 0; i < 300; ++i)
    {
        assert(!strchr(text, '?'));
        strcpy(pages[i], text);
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    }
    for (unsigned i = 300; i > 0; --i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(!strcmp(text, pages[i - 1]));
    }
    resize_screen = false;
    font_size = 0;
}

/**
 * @brief 开机停留 Music 不核验候选。离架取消深定位，锁屏保留页首但释放正文和预取槽。
 */
static void test_hidden_books(void)
{
    content = NULL;
    file_size = 4U * 1024U * 1024U;
    memset(&books_flash, 0, sizeof(books_flash));
    restart_reader();
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_SELECT, 1});
    reader_steps(1);
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_NEXT, 0});
    assert(text[0] == 'G');
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_BACK, 0});
    books_visible = false;
    gui_books_step(NULL);
    read_busy = true;
    reader_steps(3);
    assert(!opened && !books_flash.Writes);
    read_busy = false;
    for (unsigned i = 0; i < 80; ++i)
    {
        reader_steps(1);
        assert(!opened);
    }
    assert(books_flash.Writes == 1);
    bytes_read = 0;
    restart_reader();
    assert(!opened && !bytes_read && !card_chapter[0]);
    books_visible = true;
    reader_steps(4);
    assert(opened);
    books_visible = false;
    gui_books_step(NULL);
    books_foreground_step();
    assert(!opened);
    books_visible = true;
    reader_steps(80);
    assert(card_chapter[0]);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'G' && opened == 3U);
    books_visible = false;
    gui_books_step(NULL);
    books_foreground_step();
    assert(!opened);
    books_visible = true;
    reader_steps(8);
    assert(text[0] == 'G' && opened);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    assert(text[0] == 'M');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(!opened);
}

/**
 * @brief 暂停后台，原文段落 28 字节，字号锚点落在段中。按局部上界逆排再往前必须回到原文。
 */
static void test_partial_line_at_anchor(void)
{
    static char book[50000];
    memset(book, 'a', sizeof(book));
    for (unsigned i = 28; i < sizeof(book); i += 29)
    {
        book[i] = '\n';
    }
    content = book;
    file_size = sizeof(book);
    resize_screen = true;
    memset(&books_flash, 0, sizeof(books_flash));
    restart_reader();
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_SIZE, 20});
    char copy[BOOKS_PAGE_BYTES];
    strcpy(copy, text);
    unsigned progress = navigation.Progress;
    show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    assert(navigation.Progress < progress);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(navigation.Progress == progress && !strcmp(text, copy));
    resize_screen = false;
    font_size = 0;
}

/**
 * @brief 55% 跳转从 5120 字节块边界附近起排。逆翻回起排页，跨块字符和 CRLF 必须完整归入该页。
 */
static void test_seek_across_block(void)
{
    const char *split[] = {"东", "\xb6\xab", "\r\n"};
    static char book[10240];
    for (unsigned i = 0; i < 3; ++i)
    {
        memset(book, 'a', sizeof(book));
        memcpy(book + 5119, split[i], strlen(split[i]));
        memcpy(book + 5119 + strlen(split[i]), "Harbor", 6);
        content = book;
        file_size = sizeof(book);
        memset(&books_flash, 0, sizeof(books_flash));
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        interact(SERVICE_GUI_INPUT_BOOK_SEEK, 550);
        for (unsigned j = 0; j < 20 && navigation.Progress > 500; ++j)
        {
            show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        }
        assert(!strncmp(text, i == 2 ? "Harbor" : "东Harbor", i == 2 ? 6 : 9));
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        uint64_t offset, size, order;
        assert(gui_resume_position(1, &offset, &size, &order) && offset == 5119);
    }
}

/**
 * @brief 保存第二本书涉及非零定位。逐步注入故障，确认旧副本仍可恢复、忙后不重写、换卷能释放。
 */
static void test_flash_steps(void)
{
    bool *failures[] = {&books_flash.OpenError, &books_flash.SeekError, &books_flash.WriteError};
    file_size = 100;
    content = NULL;
    memset(&books_flash, 0, sizeof(books_flash));
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    for (unsigned i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i)
    {
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        assert(text[0] == 'G');
        interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
        unsigned before = warnings;
        *failures[i] = true;
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        assert(warnings > before);
        *failures[i] = false;
        restart_reader();
    }
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'G');
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    unsigned writes = books_flash.Writes;
    books_flash.SyncBusy = true;
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(books_flash.Writes == writes + 1 && books_background_step() == 10);
    books_flash.SyncBusy = false;
    reader_steps(40);
    assert(books_flash.Writes == writes + 1);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'M');
    gui_books_step(&(Service_GUI_InputTypeDef){SERVICE_GUI_INPUT_BOOK_BACK, 0});
    reader_steps(1);
    flash.Mounted = false;
    ++flash.Sequence;
    reader_steps(2);
    flash.Mounted = true;
    reader_steps(80);
    assert(books_flash.Writes == writes + 2);
}

/**
 * @brief 页首恰好是软折行内的章名片段时按正文显示。随后真正的独立章头另起一页。
 */
static void test_wrapped_heading(void)
{
    content = "12345678901234567890123456789012第一章 假标题\r\n第二章 远方\r\n港口";
    file_size = strlen(content);
    memset(&books_flash, 0, sizeof(books_flash));
    restart_reader();
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(!heading[0] && !strcmp(text, "第一章 假标题"));
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(!strcmp(heading, "第二章 远方") && !strcmp(text, "港口"));
    reader_steps(80);
    assert(navigation.Current == 1 && navigation.Count == 1 && !strcmp(text, "港口"));
}

/**
 * @brief 偏好短写保留上一份，合法 CRC 下的非法字号或主题只能回退，不影响同书记录。
 */
static void test_reader_bad_preferences(void)
{
    memset(&books_flash, 0, sizeof(books_flash));
    content = NULL;
    file_size = 100;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SIZE, 18);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    books_flash.ShortWrite = true;
    unsigned before = warnings;
    interact(SERVICE_GUI_INPUT_BOOK_NIGHT, 1);
    assert(active_night && warnings > before);
    books_flash.ShortWrite = false;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(active_pixels == 18 && !active_night);
    interact(SERVICE_GUI_INPUT_BOOK_NIGHT, 1);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(active_pixels == 18 && active_night);
    for (int side = 1; side >= 0; --side)
    {
        for (unsigned i = 0; i + 512 <= books_flash.Files[side].Length; i += 512)
        {
            uint8_t *slot = books_flash.Files[side].Data + i;
            if (slot[6] == 2)
            {
                slot[40 + side] = side ? 2 : 17;
                uint32_t crc = books_crc32(slot, 508);
                for (unsigned j = 0; j < 4; ++j)
                {
                    slot[508 + j] = (uint8_t)(crc >> (8U * j));
                }
            }
        }
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
        assert(active_pixels == (side ? 18 : 16) && !active_night);
    }
    uint64_t offset, size, order;
    assert(gui_resume_position(0, &offset, &size, &order) && offset == 32);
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
    assert(shown == 2 && strcmp(first_folder, "Z") == 0);
    assert(card_progress == 640 && !strcmp(card_chapter, "No chapters found"));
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
        assert(!card_chapter[0]);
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
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(active_pixels == 16 && !active_night);
    interact(SERVICE_GUI_INPUT_BOOK_SIZE, 14);
    assert(active_pixels == 14 && !active_night);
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
    assert(text[0] == 'm' && active_night && active_pixels == 14);
    restart_reader();
    assert(gui_resume_preferences(&pixels, &night) && pixels == 14 && night);
    assert(active_night);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'g');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'm');

    /* 反向场景：只切日夜，晚到的 14 px 要恢复，刚选的日间不被存档覆盖。 */
    flash = (Volume_StatusTypeDef){false, 0};
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_NIGHT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_NIGHT, 0);
    assert(active_pixels == 16 && !active_night);
    flash = (Volume_StatusTypeDef){true, 3};
    interact(SERVICE_GUI_INPUT_NONE, 0);
    assert(active_pixels == 14 && !active_night && text[0] == 'm');
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(active_pixels == 14 && !active_night && text[0] == 'm');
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
    /* 目录项损坏造成一侧声明长度超限，不能阻断另一侧的完整记录，也不能分配新代次。 */
    books_flash.Files[1].Length = BOOKS_SAVED_COUNT * 512U + 1U;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'g');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(books_flash.Writes == writes);
    books_flash.Files[1].Length = 512;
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
 * @brief 首屏可读后才触发顺读，后台完成才发布一次汇总。正文与预取独立定位，结束全部释放。
 */
static void test_chapter_job(void)
{
    static char book[8200];
    memset(book, 'a', sizeof(book));
    memcpy(book, "开头\n", 7);
    strcpy(book + 8188, "\n楔子\nB");
    content = book;
    file_size = strlen(content);
    lock_env_log_reset();
    bytes_read = 0;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(bytes_read == 1024 && strstr(text, "开头") == text);
    for (unsigned i = 0; i < 12; ++i)
    {
        books_foreground_step();
        books_background_step();
    }
    assert(lock_env_log_count() == 2);
    assert(strstr(lock_env_log_text(1), "Index ready count=1") != NULL);
    assert(bytes_read == file_size + 1024 && opened == 1);
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    gui_books_step(&back);
    books_foreground_step();
    assert(!opened);
}

/**
 * @brief 首屏和目录补齐后都截断在章首；空行不能产生额外空页，标题后接正文。
 */
static void test_chapter_turns(void)
{
    content = "前言\n第一章 早春\n甲\n\n\n第二章\n后记\n乙";
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(!strcmp(text, "前言") && !strcmp(navigation.Status, "Indexing..."));
    books_foreground_step();
    books_background_step();
    gui_books_step(NULL);
    assert(strcmp(text, "前言") == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(heading, "第一章 早春") == 0 && strcmp(text, "甲") == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(heading, "第二章") == 0 && text[0] == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(heading, "后记") == 0 && strcmp(text, "乙") == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    assert(strcmp(heading, "第二章") == 0 && text[0] == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    assert(strcmp(heading, "第一章 早春") == 0 && strcmp(text, "甲") == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    assert(strcmp(text, "前言") == 0 && heading[0] == 0);
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    gui_books_step(&back);
    books_foreground_step();
    assert(!opened);
}

/**
 * @brief 逐档核对长标题换行、原始回目的分行及其后正文，正反向返回同一文字。
 */
static void test_chapter_sizes(void)
{
    const char *title = "第二章 山川大海与看不见的灯塔山川大海与看不见的灯塔山川大海与看不见的灯塔山川大海与看不见的灯塔";
    static char book[512];
    snprintf(book, sizeof(book), "第一回\n春风拂柳岸　夜雨过石桥\n原文\n%s\n乙\n尾声\n丙", title);
    content = book;
    file_size = strlen(content);
    for (font_size = 14; font_size <= 20; font_size += 2)
    {
        /* 每档从新卷书首开始，上一档停在第二章。 */
        sd.Sequence += 2;
        scan();
        gui_books_step(NULL);
        show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
        books_foreground_step();
        books_background_step();
        gui_books_step(NULL);
        assert(strncmp(heading, "第一回\n", 10) == 0 && strcmp(text, "原文") == 0);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strcmp(text, "乙") == 0 && strchr(heading, '\n'));
        char copy[512];
        strcpy(copy, heading);
        char *out = copy;
        for (char *s = copy; *s; s++)
        {
            if (*s != '\n')
            {
                *out++ = *s;
            }
        }
        *out = 0;
        assert(strcmp(copy, title) == 0);
        strcpy(copy, heading);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(strcmp(heading, "尾声") == 0 && strcmp(text, "丙") == 0);
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(strcmp(heading, copy) == 0 && strcmp(text, "乙") == 0);
        const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
        gui_books_step(&back);
        books_foreground_step();
    }
    font_size = 0;
}

/**
 * @brief 索引晚到时保留第三段原文页首。旧版第二页回退会跨章，重排应当阻止它。
 */
static void test_late_chapters(void)
{
    content = "序章\n前言\n甲\n乙\n丙\n丁\n尾声\n戊";
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(text, "甲\n乙") == 0);
    books_foreground_step();
    books_background_step();
    gui_books_step(NULL);
    assert(strcmp(text, "甲\n乙") == 0 && !heading[0]);
    show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    assert(strcmp(heading, "序章") == 0 && strcmp(text, "前言") == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(text, "甲\n乙") == 0 && !heading[0]);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(text, "丙\n丁") == 0);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(strcmp(heading, "尾声") == 0 && strcmp(text, "戊") == 0);
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    gui_books_step(&back);
    books_foreground_step();
}

/**
 * @brief 预取进行中换书，旧卷最后一块已发布也不能被新会话使用。新书无章节必须可正常读。
 */
static void test_cancel_index(void)
{
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = "第一章\n上一册";
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    books_foreground_step();
    gui_books_step(&back);
    books_foreground_step();
    content = "别册\n无章节";
    file_size = strlen(content);
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    books_background_step();
    gui_books_step(NULL);
    assert(!heading[0] && !strcmp(text, "别册\n无章节"));
    books_foreground_step();
    books_background_step();
    gui_books_step(NULL);
    assert(!heading[0] && !strcmp(text, "别册\n无章节"));
    gui_books_step(&back);
    books_foreground_step();

    content = NULL;
    file_size = 50U * 1024U * 1024U;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    books_foreground_step();
    assert(opened == 3U);
    close_busy = true;
    gui_books_step(&back);
    assert(books_foreground_step() == 10U && opened == 3U);
    close_busy = false;
    books_foreground_step();
    assert(!opened);
    books_background_step();
}

/**
 * @brief 前台同时收到正文请求和后台还块，先答正文，再保证至少有下一轮继续预取。
 */
static void test_prefetch_resume(void)
{
    content = NULL;
    file_size = 50U * 1024U * 1024U;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    books_foreground_step();
    assert(opened == 3U);
    for (unsigned i = 1; i < 31; ++i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    }
    const Service_GUI_InputTypeDef next = {SERVICE_GUI_INPUT_BOOK_NEXT, 0};
    gui_books_step(&next);
    books_background_step();
    unsigned before = wakes;
    uint32_t wait = books_foreground_step();
    assert(offset == 2048 && (wait == 0U || wakes != before));
    books_foreground_step();
    assert(offset == 8192);
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    gui_books_step(&back);
    books_foreground_step();
    books_background_step();
    assert(!opened);
}

/**
 * @brief 两个槽都在使用且原文块已移交后台时拔卡，失效令牌需释放，不得发布目录完成。
 */
static void test_index_unmount(void)
{
    content = NULL;
    file_size = 50U * 1024U * 1024U;
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    books_foreground_step();
    assert(opened == 3U);
    Volume_StatusTypeDef mounted = sd;
    sd = (Volume_StatusTypeDef){false, mounted.Sequence + 1};
    lock_env_log_reset();
    assert(books_foreground_step() == UINT32_MAX && !opened);
    scan();
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_CLOSED && lock_env_log_count() == 0);
    sd = (Volume_StatusTypeDef){true, mounted.Sequence + 2};
    scan();
    gui_books_step(NULL);
}

/**
 * @brief 在假机内盘构造早期格式的槽或损坏摘要；重算校验后只能由内容检查判定。
 * @param[in,out] data 512 字节槽。
 */
static void seal_record(uint8_t *data)
{
    uint32_t crc = books_crc32(data, 508);
    for (unsigned j = 0; j < 4; ++j)
    {
        data[508 + j] = (uint8_t)(crc >> (8U * j));
    }
}

/**
 * @brief 保留早期 BKS1 的相对路径、页首和代次。新版槽摘要无效时使用另一侧完整记录。
 */
static void test_card_compatibility(void)
{
    memset(&books_flash, 0, sizeof(books_flash));
    content = NULL;
    file_size = 100;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    uint8_t *old = books_flash.Files[0].Data;
    memset(old + 304, 0, 508 - 304);
    seal_record(old);
    restart_reader();
    assert(!strcmp(first_folder, "Z") && card_progress == 320 && !strcmp(card_chapter, "Chapter pending"));
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'G');
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(card_progress == 640 && !strcmp(card_chapter, "No chapters found"));
    uint8_t *next = books_flash.Files[1].Data;
    uint8_t good[512];
    memcpy(good, next, sizeof(good));
    for (unsigned fault = 0; fault < 4; ++fault)
    {
        memcpy(next, good, sizeof(good));
        switch (fault)
        {
            case 0: next[305] = 0xff; break;
            case 1: memset(next + 306, 'x', 102); break;
            case 2: next[306] = 0xff; break;
            case 3: next[415] = 0xff; break;
        }
        seal_record(next);
        restart_reader();
        assert(card_progress == 320 && !strcmp(card_chapter, "Chapter pending"));
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        assert(text[0] == 'G');
    }
}

/**
 * @brief 甲书刚显示就返回并打开乙书，乙书的身份先核验完成。即使甲书后写盘，最近一本仍为乙。
 */
static void test_read_order(void)
{
    memset(&books_flash, 0, sizeof(books_flash));
    content = NULL;
    file_size = 100;
    restart_reader();
    assert(!card_chapter[0]);
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    for (unsigned book = 0; book < 2; ++book)
    {
        const Service_GUI_InputTypeDef select = {SERVICE_GUI_INPUT_BOOK_SELECT, book};
        gui_books_step(&select);
        for (unsigned i = 0; i < 16 && visible != SERVICE_GUI_READER_TEXT; ++i)
        {
            books_foreground_step();
            gui_books_step(NULL);
        }
        assert(visible == SERVICE_GUI_READER_TEXT);
        gui_books_step(&back);
    }
    interact(SERVICE_GUI_INPUT_NONE, 0);
    assert(books_flash.Writes == 2);
    assert(!strcmp(first_folder, "Z"));
    restart_reader();
    assert(!strcmp(first_folder, "Z") && card_chapter[0]);
}

/**
 * @brief 机内盘暂忙时从网格重开刚退出的书，不能显示或再次保存较旧的已提交页。
 */
static void test_reopen_while_saving(void)
{
    memset(&books_flash, 0, sizeof(books_flash));
    content = NULL;
    file_size = 100;
    sd.Sequence += 2;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'G');
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    assert(text[0] == 'M');
    books_flash.Busy = true;
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'M');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    books_flash.Busy = false;
    interact(SERVICE_GUI_INPUT_NONE, 0);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'M');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
}

/**
 * @brief 返回后 GUI 比前台多跑一圈，书架身份取样合并了取消通知，仍须释放旧书的预取槽。
 */
static void test_probe_after_exit(void)
{
    const Service_GUI_InputTypeDef select = {SERVICE_GUI_INPUT_BOOK_SELECT, 0};
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = NULL;
    file_size = 64U * 1024U;
    sd.Sequence += 2;
    flash.Mounted = false;
    restart_reader();
    gui_books_step(&select);
    books_foreground_step();
    gui_books_step(NULL);
    books_foreground_step();
    assert(opened == 3U);
    gui_books_step(&back);
    gui_books_step(NULL);
    for (unsigned i = 0; i < 8; ++i)
    {
        books_foreground_step();
        gui_books_step(NULL);
    }
    assert(!opened && visible == SERVICE_GUI_READER_CLOSED);
    flash.Mounted = true;
    ++flash.Sequence;
    interact(SERVICE_GUI_INPUT_NONE, 0);
}

/**
 * @brief 未完成首尾取样前立即重开同一本书，仍保持本轮已翻到的页首。
 */
static void test_reopen_before_probe(void)
{
    const Service_GUI_InputTypeDef back = {SERVICE_GUI_INPUT_BOOK_BACK, 0};
    content = NULL;
    file_size = 100;
    sd.Sequence += 2;
    flash.Mounted = false;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    assert(text[0] == 'G');
    gui_books_step(&back);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'G');
    flash.Mounted = true;
    ++flash.Sequence;
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(text[0] == 'G');
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
}

/**
 * @brief 长 ASCII 前缀下索引迟到能够加速正在执行的深跳，越过首次回放区后仍可原路正翻。
 */
static void test_deep_seek(void)
{
    static char book[64001];
    for (unsigned i = 0; i < 4000; ++i)
    {
        snprintf(book + i * 16U, 17, "%04u abcdefghij\n", i);
    }
    content = book;
    file_size = strlen(book);
    restart_reader();
    show_page(SERVICE_GUI_INPUT_BOOK_SELECT);
    assert(!strcmp(navigation.Status, "Indexing..."));
    interact(SERVICE_GUI_INPUT_BOOK_SEEK, 900);
    assert(navigation.Progress == 900 && !strncmp(text, "3600 ", 5));
    for (unsigned i = 1; i <= 160; ++i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(atoi(text) == 3600 - 2 * (int)i);
    }
    for (unsigned i = 1; i <= 160; ++i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(atoi(text) == 3280 + 2 * (int)i);
    }
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
}

/**
 * @brief 无章多页、GBK 歧义尾字节、拖到两端、过期块和单页都经已提交页验证。
 */
static void test_seek(void)
{
    static char book[16002];
    for (unsigned gbk = 0; gbk < 2; ++gbk)
    {
        const char *pair = gbk ? "\xb6\xab\xb8\xdb" : "东港";
        unsigned step = strlen(pair);
        book[0] = 'A';
        for (unsigned i = 1; i + step <= 15997; i += step)
        {
            memcpy(book + i, pair, step);
        }
        strcpy(book + 15997, "\nEND");
        file_size = strlen(book);
        content = book;
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
        assert(!navigation.Single && navigation.Progress == 0 && !navigation.Count);
        interact(SERVICE_GUI_INPUT_BOOK_SEEK, 500);
        assert(navigation.Progress >= 497 && navigation.Progress <= 500);
        assert(!strchr(text, '?') && strstr(text, "东港东港"));
        char mid[128];
        strcpy(mid, text);
        interact(SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0);
        interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
        assert(!strcmp(text, mid));
        interact(SERVICE_GUI_INPUT_BOOK_SEEK, 1000);
        assert(navigation.Progress == 1000 && strstr(text, "END"));
        assert(!strchr(text, '?'));
        interact(SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0);
        interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
        assert(navigation.Progress == 1000 && strstr(text, "END"));
        const Service_GUI_InputTypeDef old = {SERVICE_GUI_INPUT_BOOK_SEEK, 500};
        gui_books_step(&old);
        books_foreground_step();
        interact(SERVICE_GUI_INPUT_BOOK_SEEK_PRESS, 0);
        assert(navigation.Progress == 1000 && strstr(text, "END"));
        interact(SERVICE_GUI_INPUT_BOOK_SEEK, 0);
        assert(!navigation.Progress && !strncmp(text, "A东港", 7));
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    }
    content = "one\ntwo\nthree\nfour\n\n\n";
    file_size = strlen(content);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    interact(SERVICE_GUI_INPUT_BOOK_SEEK, 1000);
    assert(!strcmp(text, "three\nfour") && navigation.Progress == 1000);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    content = "独页";
    file_size = strlen(content);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(navigation.Single);
    interact(SERVICE_GUI_INPUT_BOOK_SEEK, 1000);
    assert(navigation.Single && !strcmp(text, "独页"));
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
}

/**
 * @brief 前言、任意章和连续翻页使用相同的原文章界，越界下标不得改变可见页。
 */
static void test_navigation(void)
{
    memset(&books_flash, 0, sizeof(books_flash));
    content = "写在前面\n第一章 凌晨\n甲\n乙\n第二章 夜晚\n丙\n尾声\n丁";
    file_size = strlen(content);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(navigation.Count == 3 && !navigation.Current && navigation.Preface);
    assert(!strcmp(navigation.Title(2), "第二章 夜晚"));
    interact(SERVICE_GUI_INPUT_BOOK_CHAPTER, 2);
    assert(navigation.Current == 2 && !strcmp(heading, "第二章 夜晚") && !strcmp(text, "丙"));
    interact(SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0);
    assert(navigation.Current == 1 && !heading[0] && !strcmp(text, "乙"));
    interact(SERVICE_GUI_INPUT_BOOK_NEXT, 0);
    assert(navigation.Current == 2 && !strcmp(heading, "第二章 夜晚") && !strcmp(text, "丙"));
    interact(SERVICE_GUI_INPUT_BOOK_CHAPTER, 3);
    interact(SERVICE_GUI_INPUT_BOOK_CHAPTER, 4);
    assert(navigation.Current == 3 && !strcmp(heading, "尾声"));
    interact(SERVICE_GUI_INPUT_BOOK_CHAPTER, 0);
    assert(!navigation.Current && !strcmp(text, "写在前面"));
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
}

/**
 * @brief 机内盘已挂载，身份取样仍须允许索引完成。跨重启恢复章首并逆翻，覆盖三种编码与跨块标题。
 */
static void test_resume_chapters(void)
{
    static char book[BOOKS_PREFETCH_BYTES + 64U];
    memset(&books_flash, 0, sizeof(books_flash));
    for (unsigned i = 0; i < sizeof(books_test_texts) / sizeof(books_test_texts[0]); ++i)
    {
        const Books_TestTextTypeDef *fixture = &books_test_texts[i];
        uint32_t start = BOOKS_PREFETCH_BYTES - 8U;
        memcpy(book, fixture->Source, fixture->Start);
        memset(book + fixture->Start, 'a', start - fixture->Start);
        strcpy(book + start, fixture->Source + fixture->Start);
        file_size = strlen(book);
        content = book;
        sd.Sequence += 2U;
        restart_reader();
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        for (unsigned page = 1; page < 129; ++page)
        {
            show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        }
        assert(!strcmp(heading, "第一章") && !strcmp(text, "东港"));
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        assert(!opened);
        restart_reader();
        assert(!strcmp(card_chapter, "第一章"));
        interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
        assert(!strcmp(heading, "第一章") && !strcmp(text, "东港"));
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(strstr(text, "ASCII") && !heading[0]);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(!strcmp(heading, "第一章") && !strcmp(text, "东港"));
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(!heading[0] && !strcmp(text, "The end."));
        interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
        assert(!opened);
        assert(card_progress == 1000 && !strcmp(card_chapter, "第一章"));
    }
}

/**
 * @brief 从长 ASCII 后的 GBK 尾页重启，歧义字节本身也可按 UTF-8 解码，不能从页首重新猜。
 */
static void test_resume_gbk_suffix(void)
{
    static char book[2083];
    memset(book, 'a', 2080);
    memcpy(book + 2048, "\xb6\xab", 2);
    strcpy(book + 2080, "\xc2\xa9");
    content = book;
    file_size = strlen(book);
    sd.Sequence += 2U;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    for (unsigned i = 0; i < 65; ++i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    }
    assert(!strcmp(text, "漏"));
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 1);
    assert(!strcmp(text, "漏"));
    show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    assert(strstr(text, "东") == text);
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(!strcmp(text, "漏"));
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
}

/**
 * @brief 无章长文保存深处页首，重启后首次逆翻应使用附近可信原文检查点，不能从书首逐页回放。
 */
static void test_deep_resume(void)
{
    content = NULL;
    file_size = 50U * 1024U * 1024U;
    sd.Sequence += 2U;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    for (unsigned i = 0; i < 400; ++i)
    {
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    }
    assert(text[0] == 'A' + (400 * 32 % 26));
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    for (unsigned i = 0; i < 4; ++i)
    {
        interact(SERVICE_GUI_INPUT_NONE, 0);
    }
    restart_reader();
    for (unsigned i = 0; i < 4; ++i)
    {
        interact(SERVICE_GUI_INPUT_NONE, 0);
    }
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(text[0] == 'A' + (400 * 32 % 26));
    show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
    assert(text[0] == 'A' + (399 * 32 % 26));
    show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
    assert(text[0] == 'A' + (400 * 32 % 26));
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
}

/**
 * @brief 用临时实书和确定字宽验证先出首屏、流式索引万章与末章续读。
 * @param[in] path 生成器提供的只读文件。
 */
static void test_long_book(const char *path)
{
    book_stream = fopen(path, "rb");
    assert(book_stream && fseek(book_stream, 0, SEEK_END) == 0);
    file_size = (uint64_t)ftell(book_stream);
    assert(file_size == 52428800);
    freertos_stub_reset();
    sd = (Volume_StatusTypeDef){true, 1};
    flash = sd;
    files[0] = "Books/Z/";
    files[1] = "Books/Z/Same.txt";
    resize_screen = true;
    restart_reader();
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    assert(visible == SERVICE_GUI_READER_TEXT && !navigation.Count && bytes_read < file_size);
    assert(strstr(text, "00001/00") != NULL);
    unsigned first_bytes = bytes_read;
    for (unsigned step = 0; step < 20000 && !navigation.Count; ++step)
    {
        reader_steps(1);
    }
    assert(navigation.Count == 10000 && bytes_read >= file_size);
    assert(strcmp(navigation.Title(10000), "第10000章 远行 10000") == 0);
    printf("first 80 steps=%u bytes, index ready=%u chapters after %u bytes\n",
           first_bytes, navigation.Count, bytes_read);
    /* 顺读每一页。只比较可见章首标记，末章应出现在最后一个万分位。 */
    unsigned pages = 0, chapters = 0;
    do
    {
        if (pages)
        {
            show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        }
        if (heading[0])
        {
            char marker[24];
            snprintf(marker, sizeof(marker), "%05u/00", ++chapters);
            assert(navigation.Current == chapters && strstr(text, marker));
        }
        assert(++pages < 200000 && !strchr(text, '?'));
    } while (navigation.Progress != 1000);
    assert(chapters == 10000);
    printf("forward pages=%u chapter openings=%u\n", pages, chapters);
    for (unsigned pixels = 14; pixels <= 20; pixels += 2)
    {
        interact(SERVICE_GUI_INPUT_BOOK_SIZE, pixels);
        assert(active_pixels == pixels);
        interact(SERVICE_GUI_INPUT_BOOK_SEEK, 750);
        reader_steps(480);
        assert(navigation.Current == 7501 && heading[0] && strstr(text, "07501/00"));
        interact(SERVICE_GUI_INPUT_BOOK_CHAPTER, 10000);
        reader_steps(480);
        assert(navigation.Current == 10000 && heading[0] && strstr(text, "10000/00"));
        char last[BOOKS_PAGE_BYTES];
        strcpy(last, text);
        show_page(SERVICE_GUI_INPUT_BOOK_PREVIOUS);
        assert(navigation.Current == 9999 && !heading[0]);
        show_page(SERVICE_GUI_INPUT_BOOK_NEXT);
        assert(navigation.Current == 10000 && heading[0] && !strcmp(last, text));
        printf("%u px: 75%% -> 7501, chapter 10000 -> 9999 -> 10000\n", pixels);
    }
    interact(SERVICE_GUI_INPUT_BOOK_NIGHT, 1);
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(!opened && !warnings);
    sd.Sequence += 2;
    restart_reader();
    reader_steps(480);
    assert(card_progress == 999 && strcmp(card_chapter, "第10000章 远行 10000") == 0);
    uint64_t pos, length, order;
    assert(gui_resume_position(0, &pos, &length, &order) && pos == 52423557 && length == file_size);
    interact(SERVICE_GUI_INPUT_BOOK_SELECT, 0);
    reader_steps(20000);
    assert(active_pixels == 20 && active_night && navigation.Current == 10000 && strstr(text, "10000/00"));
    interact(SERVICE_GUI_INPUT_BOOK_BACK, 0);
    assert(!opened);
    printf("restored %u/1000 offset=%u night 20 px\n", card_progress, (unsigned)pos);
    assert(fclose(book_stream) == 0);
    book_stream = NULL;
}

/**
 * @brief 验证挂载、八层目录、超额、同名选择与换卡时序，并核对每次有效扫描只记录一条汇总。
 * @param[in] argc 传入长篇路径时单独执行该测试。
 * @param[in] argv 程序名及可选的长篇样本路径。
 * @return 所有断言通过为零。
 */
int main(int argc, char **argv)
{
    if (argc == 2)
    {
        test_long_book(argv[1]);
        return 0;
    }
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
    test_equivalent_reader_books();
    test_index_after_ascii();
    test_ambiguous_book();
    test_gbk_utf8_prefix();
    test_decode_failures();
    test_checkpoint_replay();
    test_trailing_blank_lines();
    test_chapter_job();
    test_chapter_turns();
    test_chapter_sizes();
    test_late_chapters();
    test_cancel_index();
    test_prefetch_resume();
    test_index_unmount();
    test_removal_before_first_frame();
    test_remount_during_open();
    test_remount_during_prefetch_open();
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
    test_resume();
    test_save_faults();
    test_identity();
    test_late_mount();
    test_invalid_offset();
    test_card_compatibility();
    test_read_order();
    test_reopen_while_saving();
    test_probe_after_exit();
    test_reopen_before_probe();
    test_navigation();
    test_deep_seek();
    test_seek();
    test_resume_chapters();
    test_resume_gbk_suffix();
    test_deep_resume();
    test_reader_size();
    test_reader_bad_preferences();
    test_resume_after_idle_gesture();
    test_retry_sample();
    test_gbk_after_reflow();
    test_reverse_during_index();
    test_reverse_without_index();
    test_hidden_books();
    test_partial_line_at_anchor();
    test_seek_across_block();
    test_flash_steps();
    test_wrapped_heading();
    return 0;
}
