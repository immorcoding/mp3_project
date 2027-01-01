/**
 * @file books_sim.c
 * @brief 模拟器只替换 Books 的卷事件和文件系统，注册表运行真实前后台与界面格子。
 */
#include "fakes/books_sim.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_directory.h"
#include "Service/filesystem/filesystem_file.h"
#include "Tests/stubs/books_flash/books_flash.h"

#include <stdio.h>
#include <string.h>

static Volume_StatusTypeDef card = {true, 1U};
static unsigned sample = 2U;
static unsigned cursor;
static char parent[256];

/**
 * @brief 模拟两次步骤之间快速换卡，卷序号跳二。
 * @param[in] fixture 0 空，1 单本，2 混合，3 满架，4 超限，5 缺目录，6 读取失败，7 相似长名，8 路径上限满架，9 阅读故障与恢复，10 满架移走第一本。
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
 * @return SD 当前状态，Flash 在场景内持续挂载。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    return volume == VOLUME_ID_SD ? card : (Volume_StatusTypeDef){true, 1U};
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
    if (volume == SERVICE_FILESYSTEM_VOLUME_FLASH)
    {
        return books_flash_root(path, directory);
    }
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
    if (directory.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_next(entry);
    }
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
    if ((sample == 9U) && (i < 4U))
    {
        static const char *const problems[] = {"Broken.txt", "Empty.txt", "Slow.txt", "Valid.txt"};
        strcpy(entry->Name, problems[i]);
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
    if ((sample == 10U) && (i < 29U))
    {
        (void)snprintf(entry->Name, sizeof(entry->Name), "Book %02u.txt", 30U - i);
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
    if (directory.Token == BOOKS_FLASH_TOKEN)
    {
        return SERVICE_OK;
    }
    return (directory.Token == card.Sequence) ? SERVICE_OK : SERVICE_INVALID_HANDLE;
}

static const char east[] = "\xef\xbb\xbf"
    "东港的清晨，雾还没有散。\r\n"
    "一只白色小船从桥下经过，水面上碎成一片的灯光跟着小船，慢慢向远处漂去。\r\n"
    "岸边的邮局刚刚开门。小满把一封信放到柜台上，又从口袋里取出一枚蓝色的邮票。\r\n"
    "“今天的船几点走？”\r\n"
    "老人指了指窗外。白船已经靠岸，船头正对着远山的缺口。\r\n"
    "河岸边的柳树又绿了。河对岸传来两声短短的汽笛。";
static const char west[] = "西港来信\nThe last ferry leaves at six.\n\n"
                           "我把那张旧船票夹在书里。票的背面有一个字：龍。\n\n六点，渡口见。";
static char long_book[1024 * 1024];
static char journal[32768];
static const char chapters[] = "一封没有邮票的信，夹在夜航日志的扉页。\n"
    "第１章　灯塔\r\n风从海面上来，带着淡淡的盐味。\n老船长把望远镜递给我，指了指岸边。\n"
    "第二章　天还没有亮的时候，我们已经离开了熟悉的港湾\n"
    "桥边的渔船刚刚点起灯。\n远处一声汽笛，惊起一群白鸟。\n"
    "第三回\n春风拂柳岸　夜雨过石桥\n水面像一面镜子。\n"
    "尾声\n最后一班船，终于靠岸了。";

typedef struct
{
    const char *Text;
    uint32_t Position;
    unsigned Delay;
} BooksSim_FileTypeDef;
static BooksSim_FileTypeDef slots[2];

/**
 * @brief 书籍按完整路径使用不同字节流。故障卡分别提供打开失败、空书和慢读。
 * @param[in] volume 目标卷。
 * @param[in] path 请求的完整相对路径。
 * @param[in] mode 只读模式。
 * @param[out] file 本次挂载有效的文件令牌。
 * @return 正常打开、卡失效或文件无法打开。
 */
Service_StatusTypeDef Service_Filesystem_OpenFile(Service_Filesystem_VolumeTypeDef volume,
                                                  const char *path, Service_Filesystem_FileModeTypeDef mode,
                                                  Service_Filesystem_FileHandleTypeDef *file)
{
    if (volume == SERVICE_FILESYSTEM_VOLUME_FLASH)
    {
        return books_flash_open(path, mode, file);
    }
    printf("[books] select %s\n", path);
    if ((volume != SERVICE_FILESYSTEM_VOLUME_SD) || !card.Mounted || (mode != SERVICE_FILESYSTEM_FILE_MODE_READ))
    {
        return SERVICE_NOT_READY;
    }
    if (strcmp(path, "Books/Broken.txt") == 0)
    {
        return SERVICE_NOT_FOUND;
    }
    unsigned slot = slots[0].Text ? 1U : 0U;
    BooksSim_FileTypeDef *opened = &slots[slot];
    if (opened->Text != NULL)
    {
        return SERVICE_BUSY;
    }
    opened->Delay = strcmp(path, "Books/Slow.txt") == 0 ? 150U : 0U;
    opened->Text = strcmp(path, "Books/West/Harbor.txt") == 0 ? west : east;
    if (sample == 7U)
    {
        if (!long_book[0])
        {
            size_t used = 0;
            for (unsigned i = 1; i <= 10000; ++i)
            {
                used += snprintf(long_book + used, sizeof(long_book) - used,
                    "第%05u章 那些没有寄出去的信与遥远的山海\n海边的来信 %05u。\n", i, i);
            }
            used = 0;
            for (unsigned i = 1; i <= 600; ++i)
            {
                used += snprintf(journal + used, sizeof(journal) - used, "第%03u天。海上风平浪静。\r\n", i);
            }
        }
        opened->Text = strstr(path, "上卷") ? long_book : journal;
    }
    else if (strcmp(path, "Books/夜航日志.txt") == 0)
    {
        opened->Text = chapters;
    }
    else if (strcmp(path, "Books/Empty.txt") == 0)
    {
        opened->Text = "";
    }
    else if (strcmp(path, "Books/Valid.txt") == 0)
    {
        opened->Text = "雨停了。\n现在可以出发了。";
    }
    else if ((sample == 4U) && (strcmp(path, "Books/Book 01.txt") == 0))
    {
        opened->Text = "换了新书。\n第一行从这里开始。";
    }
    opened->Position = 0U;
    file->Token = card.Sequence * 2U + slot;
    return SERVICE_OK;
}

/**
 * @brief 返回当前脚本文件的实际字节数。
 * @param[in] file 本次令牌。
 * @param[out] size 文件字节数。
 * @return 成功或已换卡。
 */
Service_StatusTypeDef Service_Filesystem_GetFileSize(Service_Filesystem_FileHandleTypeDef file, uint64_t *size)
{
    BooksSim_FileTypeDef *opened = &slots[file.Token & 1U];
    *size = opened->Text == east ? (50U * 1024U * 1024U) : strlen(opened->Text);
    return file.Token / 2U == card.Sequence ? SERVICE_OK : SERVICE_INVALID_HANDLE;
}

/**
 * @brief 模拟同一书籍内的逆翻绝对定位。
 * @param[in] file 当前文件。
 * @param[in] offset 原文字节位置。
 * @return 越界或换卷时报错。
 */
Service_StatusTypeDef Service_Filesystem_SeekFile(Service_Filesystem_FileHandleTypeDef file, uint64_t offset)
{
    if (file.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_seek(offset);
    }
    uint64_t size;
    if ((Service_Filesystem_GetFileSize(file, &size) != SERVICE_OK) || (offset > size))
    {
        return SERVICE_ERROR;
    }
    BooksSim_FileTypeDef *opened = &slots[file.Token & 1U];
    opened->Position = (uint32_t)offset;
    if (opened->Text == east && (offset + 1024U == size || offset + 1025U == size))
    {
        /* 延迟末块，含目录未完成时回看前一字节的请求，让旧目标在下一次拖动期间返回。 */
        opened->Delay = 150U;
    }
    return SERVICE_OK;
}

/**
 * @brief 让东港文本在 BOM 后第一个字中间短读，记录应用实际请求和收到的字节数。
 * @param[in] file 文件令牌。
 * @param[out] buffer 前台提供的字节缓冲区。
 * @param[in] requested 请求字节数。
 * @param[out] transferred 实际字节数。
 * @return 成功、忙或卷已失效。
 */
Service_StatusTypeDef Service_Filesystem_ReadFile(Service_Filesystem_FileHandleTypeDef file, void *buffer,
                                                  uint32_t requested, uint32_t *transferred)
{
    if (file.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_read(buffer, requested, transferred);
    }
    BooksSim_FileTypeDef *opened = &slots[file.Token & 1U];
    *transferred = 0U;
    if (file.Token / 2U != card.Sequence)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (opened->Delay != 0U)
    {
        if (opened->Delay == 150U)
        {
            printf("[books] busy seq=%u offset=%u\n", (unsigned)card.Sequence, (unsigned)opened->Position);
        }
        --opened->Delay;
        return SERVICE_BUSY;
    }
    uint32_t length = (uint32_t)strlen(opened->Text);
    uint32_t remaining = opened->Text == east ? (50U * 1024U * 1024U) - opened->Position : length - opened->Position;
    if ((opened->Position == 0U) && (opened->Text == east))
    {
        remaining = 5U;
    }
    *transferred = requested < remaining ? requested : remaining;
    /* 重复原文模拟长书，只在最开头保留 BOM。 */
    for (uint32_t i = 0; i < *transferred; i++)
    {
        uint32_t pos = opened->Position + i;
        ((char *)buffer)[i] = opened->Text[pos < length ? pos : 3U + ((pos - 3U) % (length - 3U))];
    }
    opened->Position += *transferred;
    if ((sample == 3U) && (opened->Position == 1024U))
    {
        /* 让第一次续块跨过几次翻页手势。 */
        opened->Delay = 150U;
    }
    printf("[books] read requested=%u received=%u total=%u\n", requested, *transferred, opened->Position);
    return SERVICE_OK;
}

/**
 * @brief 关闭模拟文件。
 * @param[in] file 文件令牌。
 * @return 成功或卷已失效。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    if (file.Token == BOOKS_FLASH_TOKEN)
    {
        return books_flash_close();
    }
    slots[file.Token & 1U].Text = NULL;
    return file.Token / 2U == card.Sequence ? SERVICE_OK : SERVICE_INVALID_HANDLE;
}
