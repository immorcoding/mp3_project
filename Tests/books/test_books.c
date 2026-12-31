/**
 * @file test_books.c
 * @brief 用假 SD 目录和卷事件驱动真实应用步骤，从 GUI 使用的格子观察完整书架与选书。
 */
#include "APP/apps/books/books_app.h"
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

/**
 * @brief 替身记录 GUI 写入需求后唤醒前台的次数。
 */
void foreground_task_wake(void)
{
    wakes++;
}

/**
 * @brief 只有第二本同名书存在，模拟第一本在扫描后失效。
 * @param[in] volume 目标卷。
 * @param[in] path 请求的书籍相对路径。
 * @param[out] info 成功时填入文件属性。
 * @return 目标可读或读取失败。
 */
Service_StatusTypeDef Service_Filesystem_GetFileInfo(Service_Filesystem_VolumeTypeDef volume,
                                                     const char *path,
                                                     Service_Filesystem_FileInfoTypeDef *info)
{
    assert(volume == SERVICE_FILESYSTEM_VOLUME_SD);
    memset(info, 0, sizeof(*info));
    return strcmp(path, "Books/Z/Same.txt") == 0 ? SERVICE_OK : SERVICE_ERROR;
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
    files[32] = "Books/A/First.tXt";
    sd.Sequence += 2;
    scan();
    assert(shelf.Count == 30 && shelf.Overflow);
    assert(lock_env_log_count() == 4);
    assert(strstr(lock_env_log_text(3), "count=30 overflow=1") != NULL);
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
    assert(lock_env_log_count() == 5);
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
