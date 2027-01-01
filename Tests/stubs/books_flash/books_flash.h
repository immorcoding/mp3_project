/**
 * @file books_flash.h
 * @brief 主机和 GUI 模拟器共用的机内盘，进程内跨应用重启保留内容。
 */
#ifndef BOOKS_FLASH_H
#define BOOKS_FLASH_H

#include "Service/filesystem/filesystem_file.h"
#include "Service/filesystem/filesystem_directory.h"

#define BOOKS_FLASH_TOKEN 0xff000000U

typedef struct
{
    char Name[32];
    uint8_t Data[32768];
    uint32_t Length;
} BooksFlash_FileTypeDef;

typedef struct
{
    BooksFlash_FileTypeDef Files[2];
    unsigned Writes;
    unsigned Opens;
    unsigned Calls;
    bool OpenError;
    bool SeekError;
    bool WriteError;
    bool SyncBusy;
    bool ShortWrite;
    bool SyncError;
    bool CloseError;
    bool Busy;
    bool ReadError;
} BooksFlash_TypeDef;

extern BooksFlash_TypeDef books_flash;
Service_StatusTypeDef books_flash_open(const char *path, Service_Filesystem_FileModeTypeDef mode,
                                       Service_Filesystem_FileHandleTypeDef *file);
Service_StatusTypeDef books_flash_seek(uint64_t target);
Service_StatusTypeDef books_flash_read(void *buffer, uint32_t requested, uint32_t *actual);
Service_StatusTypeDef books_flash_close(void);
Service_StatusTypeDef books_flash_root(const char *path, Service_Filesystem_DirectoryHandleTypeDef *dir);
Service_StatusTypeDef books_flash_next(Service_Filesystem_DirectoryEntryTypeDef *entry);

#endif /* BOOKS_FLASH_H */
