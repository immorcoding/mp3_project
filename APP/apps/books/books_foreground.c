/**
 * @file books_foreground.c
 * @brief 前台核对最新选书的完整相对路径，只在同次挂载期间回答。
 */
#include "APP/apps/books/books_app.h"
#include "APP/tasks/foreground/foreground_task.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_file.h"

#include <string.h>

static Books_SelectionTypeDef selection __attribute__((section(BOOKS_DATA_SECTION)));
static uint32_t seen;

/**
 * @brief Boot 清空 NOLOAD 中的待处理需求，空路径表示未选书。
 */
void books_foreground_init(void)
{
    memset(&selection, 0, sizeof(selection));
    seen = 0U;
}

/**
 * @brief 前台任务非阻塞取出最新选择，最多同步查询一次 SD 文件属性。重试期间也优先新选择。
 * @return 需求格暂忙返回 1 ms，目录访问忙返回重试间隔，完成或旧卷返回等待通知。
 */
uint32_t books_foreground_step(void)
{
    if (!ui_cell_read_if_changed(&books_selection_cell, &selection, &seen) &&
        ui_cell_changed(&books_selection_cell, seen))
    {
        return 1U;
    }

    Volume_StatusTypeDef sd = volume_status(VOLUME_ID_SD);
    if (!sd.Mounted || (sd.Sequence != selection.VolumeSequence) || (selection.Path[0] == 0))
    {
        selection.Path[0] = 0;
        return FOREGROUND_WAIT_FOREVER;
    }

    Service_Filesystem_FileInfoTypeDef info;
    Service_StatusTypeDef status = Service_Filesystem_GetFileInfo(SERVICE_FILESYSTEM_VOLUME_SD,
                                                                  selection.Path, &info);
    if (status == SERVICE_BUSY)
    {
        return BOOKS_BUSY_RETRY_MS;
    }
    selection.Path[0] = 0;
    if (volume_status(VOLUME_ID_SD).Sequence == sd.Sequence)
    {
        Books_ResultTypeDef result = {sd.Sequence, selection.Serial, (status == SERVICE_OK) && !info.IsDirectory};
        ui_cell_write(&books_result_cell, &result);
    }
    return FOREGROUND_WAIT_FOREVER;
}
