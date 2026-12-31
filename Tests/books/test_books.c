/**
 * @file test_books.c
 * @brief 用假 SD 目录和卷事件驱动真实应用步骤，从 GUI 使用的格子观察完整书架与选书。
 */
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/gui/gui_books.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_directory.h"
#include "Service/filesystem/filesystem_file.h"
#include "Tests/stubs/freertos/freertos_stub.h"
#include "Tests/stubs/lock_env/lock_env_stub.h"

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
static char text[BOOKS_BLOCK_BYTES + 1U];

/**
 * @brief 只记录应用送给渲染器的可见内容。
 * @param[in] state 阅读状态。
 * @param[in] body 正文或 NULL。
 * @return 同步接收成功。
 */
Service_StatusTypeDef Service_GUI_ReaderApply(Service_GUI_ReaderStateTypeDef state, const char *body)
{
    visible = state;
    strcpy(text, body != NULL ? body : "");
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
 * @brief 按需提供带 BOM 的开头与长正文。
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
        memset(buffer, 'A', requested);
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
 * @return 成功或换卡失效。
 */
Service_StatusTypeDef Service_Filesystem_CloseDirectory(Service_Filesystem_DirectoryHandleTypeDef directory)
{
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
 * @brief 验证挂载、八层目录、超额、同名选择与换卡时序，并核对每次有效扫描只记录一条汇总。
 * @return 所有断言通过为零。
 */
int main(void)
{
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
    assert(visible == SERVICE_GUI_READER_TEXT && strcmp(text, "海上来信\r\nA blue boat.") == 0);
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
    assert(books_foreground_step() == UINT32_MAX && !opened);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_TEXT && strlen(text) == 1023 && text[1022] == 'A');
    gui_books_step(&back);
    content = "风\xed\xa0\x80" "A\xf0";
    file_size = strlen(content);
    gui_books_step(&valid);
    assert(books_foreground_step() == UINT32_MAX);
    gui_books_step(NULL);
    assert(visible == SERVICE_GUI_READER_TEXT && strcmp(text, "风???A?") == 0);
    gui_books_step(&back);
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
