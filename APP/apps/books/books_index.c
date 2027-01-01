/**
 * @file books_index.c
 * @brief GUI 交出旧目录后才发起新需求。原文块由前后台两任务轮流独占，SD 文件只归前台。
 */
#include "APP/apps/books/books_index.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/foreground/foreground_task.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/log/log_service.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

typedef struct
{
    uint32_t Volume;
    uint32_t Serial;
    uint64_t First;
    uint64_t Size;
    Books_EncodingTypeDef Encoding;
} Books_IndexRequestTypeDef;

typedef struct
{
    uint32_t Volume;
    uint32_t Serial;
    Books_IndexTypeDef Index;
} Books_IndexResultTypeDef;

typedef struct
{
    Books_IndexRequestTypeDef Job;
    uint32_t Seen;
    Service_Filesystem_FileHandleTypeDef File;
    uint64_t Position;
    TickType_t Started;
    bool Active;
} Books_PrefetchTypeDef;

typedef struct
{
    Books_IndexRequestTypeDef Job;
    TickType_t Started;
    uint32_t Length;
    bool Begin;
    bool Last;
    bool Failed;
    uint8_t Bytes[BOOKS_PREFETCH_BYTES];
} Books_TransferTypeDef;

static UiCellTypeDef demand;
static UiCellTypeDef result;
static Books_IndexRequestTypeDef request_storage __attribute__((section(BOOKS_DATA_SECTION)));
static Books_IndexResultTypeDef result_storage __attribute__((section(BOOKS_DATA_SECTION)));
static Books_PrefetchTypeDef stream __attribute__((section(BOOKS_DATA_SECTION)));
static Books_TransferTypeDef block __attribute__((section(BOOKS_DATA_SECTION)));
static atomic_bool full;

/**
 * @brief Boot 初始化单写者需求、结果和单块交接。前台持空块，后台持满块。
 */
void books_index_boot(void)
{
    memset(&request_storage, 0, sizeof(request_storage));
    memset(&result_storage, 0, sizeof(result_storage));
    memset(&stream, 0, sizeof(stream));
    memset(&block, 0, sizeof(block));
    atomic_init(&full, false);
    ui_cell_init(&demand, &request_storage, sizeof(request_storage), foreground_task_wake);
    ui_cell_init(&result, &result_storage, sizeof(result_storage), NULL);
}

/**
 * @brief GUI 仅在首屏已经提交且已放弃旧目录所有引用后调用一次。
 * @param[in] book 当前选书。
 * @param[in] first 排除 BOM 与空行的原文起点。
 * @param[in] size 原文件长度。
 * @param[in] encoding 首屏选定的编码或未定。
 * @return 格子暂忙返回假，下一圈重试。
 */
bool books_index_start(const Books_SelectionTypeDef *book, uint64_t first, uint64_t size,
                       Books_EncodingTypeDef encoding)
{
    Books_IndexRequestTypeDef request = {book->VolumeSequence, book->Serial, first, size, encoding};
    return ui_cell_try_write(&demand, &request);
}

/**
 * @brief GUI 只接受本书本卷的只读视图。索引与字体和翻页请求无关。
 * @param[in] book 当前选书。
 * @param[out] index 有效至下次启动索引的目录。
 * @param[in,out] seen 本读者已见序号。
 * @return 成功收到匹配结果为真。
 */
bool books_index_receive(const Books_SelectionTypeDef *book, Books_IndexTypeDef *index, uint32_t *seen)
{
    Books_IndexResultTypeDef reply;
    if (ui_cell_read_if_changed(&result, &reply, seen) &&
        (reply.Volume == book->VolumeSequence) && (reply.Serial == book->Serial))
    {
        *index = reply.Index;
        return true;
    }
    return false;
}

/**
 * @brief 前台取消、换卷或预取结束时关闭第二个文件，不动正在后台解析的块。
 * @return 清理完毕返回真，暂时失败保留令牌重试。
 */
bool books_prefetch_close(void)
{
    if (stream.File.Token != 0U)
    {
        Service_StatusTypeDef status = Service_Filesystem_CloseFile(stream.File);
        if ((status != SERVICE_OK) && (status != SERVICE_INVALID_HANDLE))
        {
            return false;
        }
        stream.File.Token = 0U;
    }
    stream.Active = false;
    return true;
}

/**
 * @brief 顺读过程中不开关文件、不反复定位。书首直接从零读，后台按 First 剔除非正文前缀。
 * @param[in] path 同一选书的完整路径。
 * @return 文件接口结果，读取零字节视作截断。
 */
static Service_StatusTypeDef read_chunk(const char *path)
{
    if (stream.Job.Size > UINT32_MAX)
    {
        return SERVICE_INVALID_PARAM;
    }
    if (stream.File.Token == 0U)
    {
        Service_StatusTypeDef status = Service_Filesystem_OpenFile(SERVICE_FILESYSTEM_VOLUME_SD, path,
            SERVICE_FILESYSTEM_FILE_MODE_READ, &stream.File);
        if (status != SERVICE_OK)
        {
            return status;
        }
    }
    /* 打开可能在卷闸上等过换卡。即使得到了有效令牌，也不能沿用旧书长度去读新卡。 */
    Volume_StatusTypeDef sd = volume_status(VOLUME_ID_SD);
    if (!sd.Mounted || (sd.Sequence != stream.Job.Volume))
    {
        return SERVICE_NOT_READY;
    }
    uint64_t remaining = stream.Job.Size - stream.Position;
    uint32_t count = remaining < sizeof(block.Bytes) ? (uint32_t)remaining : sizeof(block.Bytes);
    Service_StatusTypeDef status = Service_Filesystem_ReadFile(stream.File, block.Bytes, count, &block.Length);
    if (status == SERVICE_OK)
    {
        if ((block.Length == 0U) || (block.Length > count))
        {
            return SERVICE_ERROR;
        }
        stream.Position += block.Length;
    }
    return status;
}

/**
 * @brief 前台无正文需求时读取一块，后台归还该块时再唤醒。跨步只持自己的 SD 令牌。
 * @param[in] book 同卷当前选书。
 * @return 暂忙时延后重试，其他情况等待任务通知。
 */
uint32_t books_prefetch_step(const Books_SelectionTypeDef *book)
{
    if (atomic_load_explicit(&full, memory_order_acquire))
    {
        return FOREGROUND_WAIT_FOREVER;
    }
    if (ui_cell_changed(&demand, stream.Seen))
    {
        if (!ui_cell_read_if_changed(&demand, &stream.Job, &stream.Seen))
        {
            return 1U;
        }
        stream.Active = (stream.Job.Serial == book->Serial) && (stream.Job.Volume == book->VolumeSequence);
        stream.Position = 0U;
        stream.Started = xTaskGetTickCount();
        block.Last = false;
    }
    if (!stream.Active)
    {
        return FOREGROUND_WAIT_FOREVER;
    }
    if (!block.Last)
    {
        block.Begin = stream.Position == 0U;
        uint64_t start = stream.Position;
        Service_StatusTypeDef status = read_chunk(book->Path);
        if (status == SERVICE_BUSY)
        {
            return BOOKS_BUSY_RETRY_MS;
        }
        block.Job = stream.Job;
        block.Started = stream.Started;
        block.Failed = status != SERVICE_OK;
        block.Last = block.Failed || (stream.Position == stream.Job.Size);
        if (!block.Failed && (start < stream.Job.First))
        {
            uint64_t prefix = stream.Job.First - start;
            if (prefix < block.Length)
            {
                block.Length -= (uint32_t)prefix;
                memmove(block.Bytes, block.Bytes + prefix, block.Length);
            }
            else
            {
                block.Length = 0U;
            }
        }
    }
    if (block.Last && !books_prefetch_close())
    {
        return BOOKS_BUSY_RETRY_MS;
    }
    atomic_store_explicit(&full, true, memory_order_release);
    background_task_wake();
    return FOREGROUND_WAIT_FOREVER;
}

/**
 * @brief 后台只处理一块，不持文件。发布前复核卷代次，完成时只记一条汇总。
 * @param[in] volume 本圈已挂载的 SD 序号。
 * @return 本圈已处理一个块为真，交给调用方安排下一轮文件操作。
 */
bool books_index_step(uint32_t volume)
{
    if (!atomic_load_explicit(&full, memory_order_acquire))
    {
        return false;
    }
    if ((volume != 0U) && (block.Job.Volume == volume))
    {
        if (block.Begin)
        {
            books_chapters_begin((uint32_t)block.Job.First, block.Job.Encoding);
        }
        Books_IndexTypeDef index = block.Failed ? (Books_IndexTypeDef){.State = BOOKS_INDEX_ERROR} :
            books_chapters_feed(block.Bytes, block.Length, block.Last);
        if (block.Last && (volume_status(VOLUME_ID_SD).Sequence == volume))
        {
            Books_IndexResultTypeDef reply = {volume, block.Job.Serial, index};
            ui_cell_write(&result, &reply);
            bool failed = index.State == BOOKS_INDEX_ERROR;
            const char *state = failed ? "error" : (index.Count ? "ready" : "empty");
            char line[96];
            (void)snprintf(line, sizeof(line), "Index %s count=%lu ms=%lu capacity=%lu", state,
                (unsigned long)index.Count, (unsigned long)(xTaskGetTickCount() - block.Started),
                (unsigned long)(2U * BOOKS_CHAPTERS * sizeof(Books_ChapterTypeDef)));
            (void)Service_Log_Post(failed ? SERVICE_LOG_LEVEL_WARN : SERVICE_LOG_LEVEL_INFO, "BOOKS", line);
        }
    }
    atomic_store_explicit(&full, false, memory_order_release);
    foreground_task_wake();
    return true;
}
