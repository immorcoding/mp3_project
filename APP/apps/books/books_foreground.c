/**
 * @file books_foreground.c
 * @brief 从选中书籍读取有界原文块。文件令牌始终由前台任务持有。
 */
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/books_resume.h"
#include "APP/apps/books/books_index.h"
#include "APP/tasks/foreground/foreground_task.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/log/log_service.h"

#include <stdio.h>
#include <string.h>

typedef struct
{
    Books_SelectionTypeDef Session; /**< 当前正文会话，临时复核文件不会替换它。 */
    Books_SelectionTypeDef Selection;
    Books_SelectionTypeDef Next;
    Books_ResultTypeDef Result;
    uint64_t Position;
    bool Idle;
    Service_Filesystem_FileHandleTypeDef File;
    uint32_t Seen;
    TickType_t Started;
    bool Closing;
    bool Seeking;
} Books_ReadTypeDef;

static Books_ReadTypeDef reader __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief Boot 清空 NOLOAD 中的待处理需求，空路径表示未选书。
 */
void books_foreground_init(void)
{
    memset(&reader, 0, sizeof(reader));
}

/**
 * @brief 前台释放当前令牌。仅成功或槽已失效时丢弃令牌，失败留给下一步重试。
 * @return 本次清理是否已完成。
 */
static bool books_close(void)
{
    if (reader.File.Token != 0U)
    {
        Service_StatusTypeDef status = Service_Filesystem_CloseFile(reader.File);
        if ((status != SERVICE_OK) && (status != SERVICE_INVALID_HANDLE))
        {
            return false;
        }
        reader.File.Token = 0U;
        reader.Position = 0U;
    }
    return true;
}

/**
 * @brief 从书首去掉连续空行，保留 BOM 标记与正文行首缩进。
 * @param[in,out] result 仅在原文块满或文件结束时移动有效字节，Offset 始终指向原文件。
 */
static void books_skip_blank_lines(Books_ResultTypeDef *result)
{
    if ((result->Offset == 0U) && (result->Length >= 3U) &&
        (memcmp(result->Bytes, "\xef\xbb\xbf", 3U) == 0))
    {
        result->Utf8Bom = true;
    }
    uint32_t skip = 0U;
    uint32_t pos = ((result->Offset == 0U) && result->Utf8Bom) ? 3U : 0U;
    while (pos < result->Length)
    {
        uint8_t c = result->Bytes[pos];
        if ((c == '\r') || (c == '\n'))
        {
            skip = pos + 1U;
        }
        else if ((c != ' ') && (c != '\t'))
        {
            break;
        }
        ++pos;
    }
    if (pos == result->Length)
    {
        skip = pos;
    }
    if (skip != 0U)
    {
        result->Offset += skip;
        result->Length -= skip;
        memmove(result->Bytes, result->Bytes + skip, result->Length);
    }
}

/**
 * @brief 检查文件调用期间是否换卡、返回书架或改选。只读无锁状态，不占用格子。
 * @return 仍可继续当前操作时为真。
 */
static bool books_request_current(void)
{
    Volume_StatusTypeDef sd = volume_status(VOLUME_ID_SD);
    return sd.Mounted && (sd.Sequence == reader.Selection.VolumeSequence) &&
           !ui_cell_changed(&books_selection_cell, reader.Seen);
}

/**
 * @brief 前台只打开 SD 文件，每次调用最多读一次。离屏取样时调用方可在同一步内限次补读。
 * @return 成功或文件错误，短读保留当前进度供下一次调用继续。
 */
static Service_StatusTypeDef books_read(void)
{
    Books_ResultTypeDef *result = &reader.Result;
    if (reader.File.Token == 0U)
    {
        Service_StatusTypeDef status = Service_Filesystem_OpenFile(SERVICE_FILESYSTEM_VOLUME_SD,
            reader.Selection.Path, SERVICE_FILESYSTEM_FILE_MODE_READ, &reader.File);
        if (status != SERVICE_OK)
        {
            return status;
        }
    }
    /* 按路径打开在卷闸上等过换卡时，会拿到新卷的有效令牌。此时只能关，不能继续定位或读。 */
    if (!books_request_current())
    {
        return SERVICE_NOT_READY;
    }
    if ((result->Length == 0U) && (result->Offset != reader.Position))
    {
        /* FatFs 回退会重走簇链。长距离先回零，再按前向预算逐步逼近，期间可换书。 */
        uint64_t target = result->Offset;
        if (!reader.Selection.Short && (target < reader.Position) && (target > BOOKS_SEEK_STEP))
        {
            target = 0;
        }
        else if (!reader.Selection.Short && (target > reader.Position + BOOKS_SEEK_STEP))
        {
            target = reader.Position + BOOKS_SEEK_STEP;
        }
        Service_StatusTypeDef status = Service_Filesystem_SeekFile(reader.File, target);
        if (status != SERVICE_OK)
        {
            return status;
        }
        reader.Position = target;
        if (!books_request_current())
        {
            return SERVICE_NOT_READY;
        }
        if (target != result->Offset)
        {
            reader.Seeking = true;
            return SERVICE_OK;
        }
    }
    if (result->Size == 0U)
    {
        Service_StatusTypeDef status = Service_Filesystem_GetFileSize(reader.File, &result->Size);
        if ((status != SERVICE_OK) || (result->Size == 0U))
        {
            return status;
        }
        if (!books_request_current())
        {
            return SERVICE_NOT_READY;
        }
    }
    if (result->Offset >= result->Size)
    {
        return result->Offset == result->Size ? SERVICE_OK : SERVICE_ERROR;
    }
    uint64_t remaining = result->Size - result->Offset;
    uint32_t capacity = result->Identify ? BOOKS_IDENT_BYTES : BOOKS_BLOCK_BYTES;
    uint32_t limit = remaining < capacity ? (uint32_t)remaining : capacity;
    uint32_t count;
    Service_StatusTypeDef status = Service_Filesystem_ReadFile(reader.File, result->Bytes + result->Length,
                                                             limit - result->Length, &count);
    if (status == SERVICE_OK)
    {
        if (count == 0U)
        {
            return SERVICE_ERROR;
        }
        reader.Position += count;
        result->Length += count;
        if (result->Identify && (result->Length == limit))
        {
            if (result->Offset == 0U)
            {
                result->HeadCrc = books_crc32(result->Bytes, limit);
                if (result->Size > limit)
                {
                    result->Offset = result->Size - limit;
                    result->Length = 0U;
                    return SERVICE_OK;
                }
            }
            result->TailCrc = books_crc32(result->Bytes, limit);
        }
        else if (!result->Identify && (reader.Selection.Offset == 0U) && (result->Length == limit))
        {
            books_skip_blank_lines(result);
        }
    }
    return status;
}

/**
 * @brief 前台不等格子。换书或取消时先清理旧文件，读取和关闭后再核对挂载与最新需求。
 * @return 格子暂忙返回 1 ms，文件忙或关闭失败延后重试，有后续短读立即再调，空闲等通知。
 */
uint32_t books_foreground_step(void)
{
    Books_SelectionTypeDef *selection = &reader.Selection;
    Books_ResultTypeDef *result = &reader.Result;
    if (ui_cell_changed(&books_selection_cell, reader.Seen))
    {
        uint32_t seen = reader.Seen;
        if (!ui_cell_read_if_changed(&books_selection_cell, &reader.Next, &seen))
        {
            return 1U;
        }
        /* 首尾取样复用正文槽。索引以实际选书为准，临时借出正文槽不代表离开阅读。 */
        bool switched = (reader.Session.VolumeSequence != reader.Next.VolumeSequence) ||
                        (reader.Next.Identify ? (reader.Next.OnShelf && reader.Session.Path[0]) :
                         ((reader.Session.Serial != reader.Next.Serial) ||
                          (strcmp(reader.Session.Path, reader.Next.Path) != 0)));
        bool changed = switched || (selection->VolumeSequence != reader.Next.VolumeSequence) ||
                       (strcmp(selection->Path, reader.Next.Path) != 0);
        if (switched && !books_prefetch_close())
        {
            return BOOKS_BUSY_RETRY_MS;
        }
        if ((reader.File.Token != 0U) && changed)
        {
            /* 关闭忙不推进已见序号，下一步仍会采收最新需求。 */
            if (!books_close())
            {
                return BOOKS_BUSY_RETRY_MS;
            }
            if (reader.Next.Path[0] != 0)
            {
                return 0U;
            }
        }
        reader.Seen = seen;
        *selection = reader.Next;
        if (!selection->Identify)
        {
            reader.Session = *selection;
        }
        else if (switched)
        {
            /* 连续两圈 GUI 先关闭、再核验时，需求格可能只保留后者。 */
            reader.Session.VolumeSequence = selection->VolumeSequence;
            reader.Session.Path[0] = 0;
        }
        reader.Idle = selection->IndexOnly;
        reader.Started = xTaskGetTickCount();
        memset(result, 0, sizeof(*result));
        result->VolumeSequence = selection->VolumeSequence;
        result->Serial = selection->Serial;
        result->Revision = selection->Revision;
        result->Offset = selection->Offset;
        result->Identify = selection->Identify;
        reader.Closing = false;
    }
    if (selection->Path[0] == 0)
    {
        return FOREGROUND_WAIT_FOREVER;
    }
    Volume_StatusTypeDef sd = volume_status(VOLUME_ID_SD);
    if (!sd.Mounted || (sd.Sequence != selection->VolumeSequence))
    {
        if (!books_prefetch_close() || !books_close())
        {
            return BOOKS_BUSY_RETRY_MS;
        }
        selection->Path[0] = 0;
        reader.Session.Path[0] = 0;
        return FOREGROUND_WAIT_FOREVER;
    }
    if (reader.Idle)
    {
        return reader.Session.Path[0] ? books_prefetch_step(&reader.Session) : FOREGROUND_WAIT_FOREVER;
    }
    if (!reader.Closing)
    {
        reader.Seeking = false;
        Service_StatusTypeDef status = books_read();
        if (selection->Short)
        {
            /* 离架只核对待保存页，单步首尾各 256 B。短读最多再补两次，忙时从头重试。 */
            for (unsigned reads = 1; reads < 4 && status == SERVICE_OK &&
                 result->Offset + result->Length < result->Size; ++reads)
            {
                status = books_read();
            }
            if (status == SERVICE_OK && result->Offset + result->Length < result->Size)
            {
                status = SERVICE_ERROR;
            }
        }
        if (status == SERVICE_BUSY)
        {
            if (selection->Short)
            {
                result->Offset = result->Size = result->Length = 0;
                (void)books_close();
            }
            return BOOKS_BUSY_RETRY_MS;
        }
        if (reader.Seeking || ((status == SERVICE_OK) && (result->Offset + result->Length < result->Size) &&
            (result->Length < BOOKS_BLOCK_BYTES)))
        {
            return 0U;
        }
        result->Available = status == SERVICE_OK;
        reader.Closing = true;
    }
    if ((!result->Available || (result->Offset + result->Length == result->Size)) && !books_close())
    {
        return BOOKS_BUSY_RETRY_MS;
    }
    reader.Idle = true;
    if (ui_cell_changed(&books_selection_cell, reader.Seen))
    {
        return 0U;
    }
    if (volume_status(VOLUME_ID_SD).Sequence == sd.Sequence)
    {
        ui_cell_write(&books_result_cell, result);
        if (selection->Revision != 0U)
        {
            /* 还块或首屏索引需求可能与本次翻页通知合并，再调一次才能接续空闲预取。 */
            foreground_task_wake();
        }
        if (result->Available && !selection->Identify && (selection->Revision == 0U))
        {
            /* 只在成功发布首块后汇总一次，计入短读、槽位等待和清理，不含绘制。 */
            char line[64];
            (void)snprintf(line, sizeof(line), "Open bytes=%lu ms=%lu",
                           (unsigned long)(result->Offset + result->Length),
                           (unsigned long)(xTaskGetTickCount() - reader.Started));
            (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, "BOOKS", line);
        }
    }
    return FOREGROUND_WAIT_FOREVER;
}
