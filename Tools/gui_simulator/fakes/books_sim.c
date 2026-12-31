/**
 * @file books_sim.c
 * @brief 模拟器只替换 Books 的卷事件和文件系统，注册表运行真实前后台与界面格子。
 */
#include "fakes/books_sim.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_directory.h"
#include "Service/filesystem/filesystem_file.h"

#include <stdio.h>
#include <string.h>

static Volume_StatusTypeDef card = {true, 1U};
static unsigned sample = 2U;
static unsigned cursor;
static char parent[256];

/**
 * @brief 模拟两次步骤之间快速换卡，卷序号跳二。
 * @param[in] fixture 0 空，1 单本，2 混合，3 满架，4 超限，5 缺目录，6 读取失败，7 相似长名，8 路径上限满架。
 */
void books_sim_card(unsigned fixture)
{
    sample = fixture;
    card.Sequence += 2U;
}

/**
 * @brief 与假音乐后端一起处理拔插。
 */
void books_sim_toggle_mount(void)
{
    card.Mounted = !card.Mounted;
    card.Sequence++;
}

/**
 * @brief 提供脚本控制的卷状态。
 * @param[in] volume 目标卷。
 * @return SD 当前状态，Flash 始终未挂载。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    return volume == VOLUME_ID_SD ? card : (Volume_StatusTypeDef){false, 0U};
}

/**
 * @brief 模拟根目录和两个子目录。
 * @param[in] volume 目标卷。
 * @param[in] path 卷内目录路径。
 * @param[out] directory 成功时为当前卡的令牌。
 * @return 正常、目录不存在或卷不可用。
 */
Service_StatusTypeDef Service_Filesystem_OpenDirectory(Service_Filesystem_VolumeTypeDef volume,
                                                       const char *path,
                                                       Service_Filesystem_DirectoryHandleTypeDef *directory)
{
    if (!((volume == SERVICE_FILESYSTEM_VOLUME_SD) && card.Mounted))
    {
        return SERVICE_NOT_READY;
    }
    if ((sample == 5U) || ((strcmp(path, "Books") != 0) && (strcmp(path, "Books/East") != 0) &&
                           (strcmp(path, "Books/West") != 0)))
    {
        return SERVICE_NOT_FOUND;
    }
    strcpy(parent, path);
    cursor = 0U;
    directory->Token = card.Sequence;
    return SERVICE_OK;
}

/**
 * @brief 按脚本选择的样本逐条产生目录项，非 TXT 和倒序编号交给真实扫描处理。
 * @param[in] directory 模拟目录令牌。
 * @param[out] entry 目录项或空名结束。
 * @return 成功、旧卷失效或脚本指定的介质错误。
 */
Service_StatusTypeDef Service_Filesystem_ReadDirectory(Service_Filesystem_DirectoryHandleTypeDef directory,
                                                       Service_Filesystem_DirectoryEntryTypeDef *entry)
{
    static const char *const names[] = {"West", "East", "readme.pdf", "山径手记.TXT", "夜航日志.txt",
                                        "明天的花园.tXt", "渡口.txt", "潮汐来信.txt", "慢车向北.txt"};
    unsigned i = cursor++;
    memset(entry, 0, sizeof(*entry));
    if (directory.Token != card.Sequence)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (sample == 6U)
    {
        return SERVICE_ERROR;
    }
    if ((sample == 1U) && (i == 0U))
    {
        strcpy(entry->Name, "潮汐来信.TxT");
    }
    if ((sample == 7U) && (i < 2U))
    {
        strcpy(entry->Name, (i == 0U) ? "山海之间那些没有寄出去的信 上卷.txt" :
                                        "山海之间那些没有寄出去的信 下卷.txt");
    }
    if ((sample == 8U) && (i < 30U))
    {
        /* Books/ + 245 字节书名 + .txt，恰好填满 255 字节路径。 */
        memset(entry->Name, 'W', 243U);
        (void)snprintf(entry->Name + 243, sizeof(entry->Name) - 243U, "%02u.txt", i + 1U);
    }
    if (sample == 2U)
    {
        if (strcmp(parent, "Books") == 0)
        {
            if (i < sizeof(names) / sizeof(names[0]))
            {
                strcpy(entry->Name, names[i]);
                entry->IsDirectory = i < 2U;
            }
        }
        else if (i == 0U)
        {
            strcpy(entry->Name, "Harbor.txt");
        }
    }
    if ((sample == 3U) || (sample == 4U))
    {
        unsigned count = (sample == 3U) ? 30U : 31U;
        if (i < count)
        {
            (void)snprintf(entry->Name, sizeof(entry->Name), "Book %02u.txt", count - i);
        }
    }
    return SERVICE_OK;
}

/**
 * @brief 关闭脚本目录。
 * @param[in] directory 本次使用的令牌。
 * @return 同卷成功，其他情况按换卡处理。
 */
Service_StatusTypeDef Service_Filesystem_CloseDirectory(Service_Filesystem_DirectoryHandleTypeDef directory)
{
    return (directory.Token == card.Sequence) ? SERVICE_OK : SERVICE_INVALID_HANDLE;
}

/**
 * @brief 记录选书实际请求的路径，两个 Harbor.txt 的父目录必须不同。
 * @param[in] volume 目标卷。
 * @param[in] path 请求的完整相对路径。
 * @param[out] info 存在的普通文件。
 * @return 已挂载为成功，其他情况为未就绪。
 */
Service_StatusTypeDef Service_Filesystem_GetFileInfo(Service_Filesystem_VolumeTypeDef volume,
                                                     const char *path,
                                                     Service_Filesystem_FileInfoTypeDef *info)
{
    printf("[books] select %s\n", path);
    memset(info, 0, sizeof(*info));
    return ((volume == SERVICE_FILESYSTEM_VOLUME_SD) && card.Mounted) ? SERVICE_OK : SERVICE_NOT_READY;
}
