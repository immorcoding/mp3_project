/**
 * @file books_background.c
 * @brief 后台先扫描 SD 卡 Books，完成后按需恢复或提交机内盘阅读记录。
 */
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/books_index.h"
#include "APP/tasks/background/background_task.h"
#include "APP/apps/books/books_resume.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_directory.h"

#include "Service/log/log_service.h"

#include <stdio.h>
#include <string.h>

/** @brief 后台任务独占。READ、CLOSE 和已报告故障的 RELEASE 仍持有目录。 */
typedef enum
{
    BOOKS_IDLE,
    BOOKS_OPEN,
    BOOKS_READ,
    BOOKS_CLOSE,
    BOOKS_RELEASE
} Books_PhaseTypeDef;

typedef struct
{
    Books_PhaseTypeDef Phase;
    bool IndexTurn;
    TickType_t Started;
    Books_ShelfTypeDef Shelf;
    Service_Filesystem_DirectoryHandleTypeDef Directory;
    Service_Filesystem_DirectoryEntryTypeDef Entry;
    char Parent[SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
    char Child[SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
    char Pending[BOOKS_PENDING_DIRS][SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
    size_t PendingCount;
} Books_ScanTypeDef;

static Books_ScanTypeDef scan __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief 启动任务整块初始化 SDRAM，首次见到非零卷序号时开始工作。
 */
void books_background_init(void)
{
    memset(&scan, 0, sizeof(scan));
    books_resume_init();
}

/**
 * @brief 仅在属于本次挂载时向 GUI 交出完整结果，旧卷结果丢弃。
 * @param[in] state 新的书架状态。
 * @return 本卷已完成则睡眠，换卡则马上重新对账。
 */
static uint32_t books_finish(Books_StateTypeDef state)
{
    scan.Phase = BOOKS_IDLE;
    if (volume_status(VOLUME_ID_SD).Sequence != scan.Shelf.VolumeSequence)
    {
        return 0U;
    }
    scan.Shelf.State = state;
    if (state != BOOKS_READY)
    {
        scan.Shelf.Count = 0U;
        scan.Shelf.Overflow = false;
    }
    ui_cell_write(&books_shelf_cell, &scan.Shelf);
    if (state != BOOKS_NO_CARD)
    {
        /* 只在发布扫描结果后记一行，避免逐目录挤占消息池，不记录用户路径。 */
        char line[96];
        const char *outcome = (state == BOOKS_READY) ? "ready" : ((state == BOOKS_MISSING) ? "missing" : "error");
        (void)snprintf(line, sizeof(line), "Scan %s seq=%lu count=%u overflow=%u ms=%lu", outcome,
                       (unsigned long)scan.Shelf.VolumeSequence, (unsigned)scan.Shelf.Count,
                       (unsigned)scan.Shelf.Overflow, (unsigned long)(xTaskGetTickCount() - scan.Started));
        (void)Service_Log_Post((state == BOOKS_READ_ERROR) ? SERVICE_LOG_LEVEL_WARN : SERVICE_LOG_LEVEL_INFO,
                               "BOOKS", line);
    }
    return BACKGROUND_WAIT_FOREVER;
}

/**
 * @brief 检查最后一个扩展名，目录名和文件名主体按原始 UTF-8 保留。
 * @param[in] name 单个文件名。
 * @return 扩展名是大小写任意组合的 txt 时为真。
 */
static bool books_is_text(const char *name)
{
    const char *dot = strrchr(name, '.');
    return (dot != NULL) && ((dot[1] == 't') || (dot[1] == 'T')) &&
           ((dot[2] == 'x') || (dot[2] == 'X')) &&
           ((dot[3] == 't') || (dot[3] == 'T')) && (dot[4] == 0);
}

/**
 * @brief 按文件名字节序插入，同名时用完整相对路径决胜。满架后仍检查后续书，保证截断与遍历顺序无关。
 * @param[in] name 当前文件名，含扩展名。
 */
static void books_insert(const char *name)
{
    Books_ShelfTypeDef *shelf = &scan.Shelf;
    size_t index = 0U;
    while (index < shelf->Count)
    {
        const char *path = shelf->Paths[index];
        int order = strcmp(name, strrchr(path, '/') + 1);
        if ((order < 0) || ((order == 0) && (strcmp(scan.Child, path) < 0)))
        {
            break;
        }
        index++;
    }
    if (shelf->Count == BOOKS_MAX_COUNT)
    {
        shelf->Overflow = true;
        if (index == BOOKS_MAX_COUNT)
        {
            return;
        }
    }
    else
    {
        shelf->Count++;
    }
    if (index + 1U < shelf->Count)
    {
        memmove(shelf->Paths[index + 1U], shelf->Paths[index],
                (shelf->Count - index - 1U) * sizeof(shelf->Paths[0]));
    }
    strcpy(shelf->Paths[index], scan.Child);
}

/**
 * @brief 记录一个子目录或 TXT，过长路径和遍历栈溢出时显式报错，避免冒充完整书架。
 * @return 已处理或忽略该条目为真，无法继续扫描为假。
 */
static bool books_accept(void)
{
    const char *name = scan.Entry.Name;
    if ((strcmp(name, ".") == 0) || (strcmp(name, "..") == 0) ||
        (!scan.Entry.IsDirectory && !books_is_text(name)))
    {
        return true;
    }
    size_t prefix = strlen(scan.Parent);
    size_t length = strlen(name);
    if (prefix + 1U + length >= sizeof(scan.Child))
    {
        return false;
    }
    memcpy(scan.Child, scan.Parent, prefix);
    scan.Child[prefix] = '/';
    memcpy(scan.Child + prefix + 1U, name, length + 1U);
    if (scan.Entry.IsDirectory)
    {
        if (scan.PendingCount >= BOOKS_PENDING_DIRS)
        {
            return false;
        }
        strcpy(scan.Pending[scan.PendingCount++], scan.Child);
    }
    else
    {
        books_insert(name);
    }
    return true;
}

/**
 * @brief 每步先看卷序号，再最多执行一次同步目录调用。卷任务卸载时使旧句柄失效。
 * @return 未完成返回零，槽位忙约 10 ms 后重试，完成后等卷事件。
 */
static uint32_t books_scan_step(void)
{
    Volume_StatusTypeDef sd = volume_status(VOLUME_ID_SD);
    Service_StatusTypeDef status;
    bool changed = scan.Shelf.VolumeSequence != sd.Sequence;
    if ((scan.Phase == BOOKS_RELEASE) || (changed && ((scan.Phase == BOOKS_READ) || (scan.Phase == BOOKS_CLOSE))))
    {
        /* 旧的 Open 可能在闸上等过换卡，实际拿到了新卷的句柄，也须关闭后再开始。 */
        status = Service_Filesystem_CloseDirectory(scan.Directory);
        if ((status != SERVICE_OK) && (status != SERVICE_INVALID_HANDLE))
        {
            return BOOKS_BUSY_RETRY_MS;
        }
        scan.Phase = BOOKS_IDLE;
        return 0U;
    }
    if (changed)
    {
        memset(&scan.Shelf, 0, sizeof(scan.Shelf));
        scan.Shelf.VolumeSequence = sd.Sequence;
        scan.PendingCount = 0U;
        if (!sd.Mounted)
        {
            return books_finish(BOOKS_NO_CARD);
        }
        scan.Started = xTaskGetTickCount();
        strcpy(scan.Parent, "Books");
        scan.Shelf.State = BOOKS_SCANNING;
        ui_cell_write(&books_shelf_cell, &scan.Shelf);
        scan.Phase = BOOKS_OPEN;
    }

    switch (scan.Phase)
    {
        case BOOKS_OPEN:
            status = Service_Filesystem_OpenDirectory(SERVICE_FILESYSTEM_VOLUME_SD, scan.Parent, &scan.Directory);
            if (status == SERVICE_BUSY)
            {
                return BOOKS_BUSY_RETRY_MS;
            }
            if (status != SERVICE_OK)
            {
                return books_finish(((status == SERVICE_NOT_FOUND) && (strcmp(scan.Parent, "Books") == 0))
                                    ? BOOKS_MISSING : BOOKS_READ_ERROR);
            }
            scan.Phase = BOOKS_READ;
            return 0U;

        case BOOKS_READ:
            status = Service_Filesystem_ReadDirectory(scan.Directory, &scan.Entry);
            if (status == SERVICE_BUSY)
            {
                return BOOKS_BUSY_RETRY_MS;
            }
            if ((status != SERVICE_OK) || (scan.Entry.Name[0] == 0))
            {
                scan.Phase = BOOKS_CLOSE;
                if (status != SERVICE_OK)
                {
                    scan.Shelf.State = BOOKS_READ_ERROR;
                }
            }
            else if (!books_accept())
            {
                scan.Phase = BOOKS_CLOSE;
                scan.Shelf.State = BOOKS_READ_ERROR;
            }
            return 0U;

        case BOOKS_CLOSE:
            status = Service_Filesystem_CloseDirectory(scan.Directory);
            if (status == SERVICE_BUSY)
            {
                return BOOKS_BUSY_RETRY_MS;
            }
            if ((status != SERVICE_OK) && (status != SERVICE_INVALID_HANDLE))
            {
                /* 关闭失败时 Filesystem 仍保留槽位。先报告一次错误，再单独重试释放。 */
                (void)books_finish(BOOKS_READ_ERROR);
                scan.Phase = BOOKS_RELEASE;
                return BOOKS_BUSY_RETRY_MS;
            }
            if ((status != SERVICE_OK) || (scan.Shelf.State == BOOKS_READ_ERROR))
            {
                return books_finish(BOOKS_READ_ERROR);
            }
            if (scan.PendingCount == 0U)
            {
                return books_finish(BOOKS_READY);
            }
            strcpy(scan.Parent, scan.Pending[--scan.PendingCount]);
            scan.Phase = BOOKS_OPEN;
            return 0U;

        default:
            return BACKGROUND_WAIT_FOREVER;
    }
}

/**
 * @brief 后台先推进 SD 卷切换和扫描，目录步骤结束后才给机内盘一次机会。
 * @return 仍有作业时按各自约定重试，否则等通知。
 */
uint32_t books_background_step(void)
{
    Volume_StatusTypeDef sd = volume_status(VOLUME_ID_SD);
    uint32_t volume = sd.Mounted ? sd.Sequence : 0U;
    if ((scan.Phase != BOOKS_IDLE) || (scan.Shelf.VolumeSequence != sd.Sequence))
    {
        uint32_t scan_wait = books_scan_step();
        /* 扫描最后一次 Close 也独占本步，下一圈再碰 Flash 或归还旧卷预取块。 */
        return scan_wait == BACKGROUND_WAIT_FOREVER ? 0U : scan_wait;
    }
    /* 机内盘操作和索引块各占一轮；双方都有工作时交替，归还原文块不会饿死保存。 */
    if (scan.IndexTurn && books_index_step(volume))
    {
        scan.IndexTurn = false;
        return 0U;
    }
    uint32_t wait = books_resume_step(&scan.Shelf);
    scan.IndexTurn = wait != BACKGROUND_WAIT_FOREVER;
    if (!scan.IndexTurn)
    {
        (void)books_index_step(volume);
    }
    return wait;
}
