/**
 * @file books_flash.c
 * @brief 复现定长写、短写、Sync 与 Close 故障，模拟器和主机均由循环主动驱动后台任务。
 */
#include "Tests/stubs/books_flash/books_flash.h"
#include "APP/tasks/background/background_task.h"

#include <assert.h>
#include <string.h>

BooksFlash_TypeDef books_flash;
static unsigned cursor;
static uint32_t position;
static BooksFlash_FileTypeDef *opened;

/** @brief 模拟循环总会运行后台任务，无需额外通知。 */
void background_task_wake(void)
{
}

/**
 * @brief 假盘仅有根目录。
 * @param[in] path 根目录。
 * @param[out] dir 目录令牌。
 * @return 成功。
 */
Service_StatusTypeDef books_flash_root(const char *path, Service_Filesystem_DirectoryHandleTypeDef *dir)
{
    ++books_flash.Calls;
    assert(path[0] == 0);
    (void)path;
    dir->Token = BOOKS_FLASH_TOKEN;
    cursor = 0;
    return SERVICE_OK;
}

/**
 * @brief 根据假盘真实写入长度提供目录项。
 * @param[out] entry 文件名称和实际大小。
 * @return 成功，空名表示目录结束。
 */
Service_StatusTypeDef books_flash_next(Service_Filesystem_DirectoryEntryTypeDef *entry)
{
    ++books_flash.Calls;
    memset(entry, 0, sizeof(*entry));
    while (cursor < 2)
    {
        const BooksFlash_FileTypeDef *file = &books_flash.Files[cursor++];
        if (file->Name[0])
        {
            strcpy(entry->Name, file->Name);
            entry->Size = file->Length;
            break;
        }
    }
    return SERVICE_OK;
}

/**
 * @brief 限制一个打开文件；已有文件不可原地截断。
 * @param[in] path 文件名。
 * @param[in] mode 打开模式。
 * @param[out] file 仅成功时提供令牌。
 * @return 忙、盘满、缺失或成功。
 */
Service_StatusTypeDef books_flash_open(const char *path, Service_Filesystem_FileModeTypeDef mode,
                                       Service_Filesystem_FileHandleTypeDef *file)
{
    ++books_flash.Calls;
    ++books_flash.Opens;
    assert(opened == NULL);
    if (books_flash.OpenError)
    {
        return SERVICE_ERROR;
    }
    if (books_flash.Busy)
    {
        return SERVICE_BUSY;
    }
    for (unsigned i = 0; i < 2; ++i)
    {
        BooksFlash_FileTypeDef *item = &books_flash.Files[i];
        if (strcmp(item->Name, path) == 0)
        {
            if (mode == SERVICE_FILESYSTEM_FILE_MODE_CREATE_NEW)
            {
                return SERVICE_BUSY;
            }
        }
        else if (!item->Name[0] && (mode == SERVICE_FILESYSTEM_FILE_MODE_CREATE_NEW))
        {
            assert(strlen(path) < sizeof(item->Name));
            strcpy(item->Name, path);
        }
        else
        {
            continue;
        }
        opened = item;
        position = 0;
        file->Token = BOOKS_FLASH_TOKEN;
        return SERVICE_OK;
    }
    return SERVICE_ERROR;
}

/**
 * @brief 假盘阻止越过文件末尾定位。
 * @param[in] target 字节位置。
 * @return 成功或越界。
 */
Service_StatusTypeDef books_flash_seek(uint64_t target)
{
    ++books_flash.Calls;
    if (books_flash.SeekError || target > opened->Length)
    {
        return SERVICE_ERROR;
    }
    position = (uint32_t)target;
    return SERVICE_OK;
}

/**
 * @brief 读取保存后的真实字节。
 * @param[out] buffer 接收区。
 * @param[in] requested 要求的长度。
 * @param[out] actual 实际长度。
 * @return 成功或模拟介质错误。
 */
Service_StatusTypeDef books_flash_read(void *buffer, uint32_t requested, uint32_t *actual)
{
    ++books_flash.Calls;
    if (books_flash.ReadError && (opened == &books_flash.Files[1]))
    {
        return SERVICE_ERROR;
    }
    uint32_t remaining = opened->Length - position;
    *actual = requested < remaining ? requested : remaining;
    memcpy(buffer, opened->Data + position, *actual);
    position += *actual;
    return SERVICE_OK;
}

/**
 * @brief 模拟介质写入，可在部分字节落盘后停止。
 * @param[in] file 令牌。
 * @param[in] buffer 写入数据。
 * @param[in] requested 请求长度。
 * @param[out] transferred 实际写入长度。
 * @return 盘满或成功，成功也可能短写。
 */
Service_StatusTypeDef Service_Filesystem_WriteFile(Service_Filesystem_FileHandleTypeDef file,
                                                   const void *buffer, uint32_t requested, uint32_t *transferred)
{
    ++books_flash.Calls;
    assert(file.Token == BOOKS_FLASH_TOKEN && opened != NULL);
    (void)file;
    if (books_flash.WriteError)
    {
        return SERVICE_ERROR;
    }
    ++books_flash.Writes;
    if (requested + position > sizeof(opened->Data))
    {
        return SERVICE_NO_SPACE;
    }
    *transferred = books_flash.ShortWrite ? requested / 2 : requested;
    memcpy(opened->Data + position, buffer, *transferred);
    position += *transferred;
    if (position > opened->Length)
    {
        opened->Length = position;
    }
    return SERVICE_OK;
}

/**
 * @brief 同步失败时模拟本扇区末端未写全。
 * @param[in] file 当前令牌。
 * @return 成功或介质错误。
 */
Service_StatusTypeDef Service_Filesystem_SyncFile(Service_Filesystem_FileHandleTypeDef file)
{
    ++books_flash.Calls;
    assert(file.Token == BOOKS_FLASH_TOKEN);
    (void)file;
    if (books_flash.SyncBusy)
    {
        return SERVICE_BUSY;
    }
    if (books_flash.SyncError)
    {
        opened->Data[position - 1] ^= 0x80;
        return SERVICE_ERROR;
    }
    return SERVICE_OK;
}

/**
 * @brief 关闭失败仍占用原令牌，下一次可成功释放。
 * @return 成功或模拟的写回错误。
 */
Service_StatusTypeDef books_flash_close(void)
{
    ++books_flash.Calls;
    assert(opened != NULL);
    if (books_flash.CloseError)
    {
        books_flash.CloseError = false;
        return SERVICE_ERROR;
    }
    opened = NULL;
    return SERVICE_OK;
}
