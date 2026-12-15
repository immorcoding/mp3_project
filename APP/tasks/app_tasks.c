/**
  ******************************************************************************
  * @file    app_tasks.c
  * @brief   FreeRTOS 应用任务创建和调度器启动。
  *
  * @details
  *          Create Task（Boot）先建立 Log Service 的静态消息池与 FreeRTOS 队列，再创建
  *          消费日志的 Log Task，做内存准备（可选的 SDRAM 自检、音频块池与两个信箱、注册表里各应用的 `boot_init`：
  *          音乐的曲库锁与扫描状态、界面数据格子、行缓存键表），然后创建读文件填块池的 Audio Reader Task（静态创建）、负责 SD 热插拔与挂载并发布卷事件的
  *          Volume Task（静态创建）、持有播放状态机的 Playback Task（静态创建）、轮流调各应用前台 step 的 Foreground Task（静态创建）、
  *          监控 Task、独占 LVGL 执行上下文的 GUI Task 以及轮流调后台作业（曲库扫描、Flash 回收）的 Background Task（静态创建）。
  *          所有任务创建成功后 Create Task 自删。
  ******************************************************************************
  */

#include "APP/tasks/app_tasks.h"

#include "APP/apps/app_table.h"
#include "APP/tasks/audio_reader/audio_reader_task.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/foreground/foreground_task.h"
#include "APP/tasks/log/log_task.h"
#include "APP/tasks/monitor/monitor_task.h"
#include "APP/tasks/playback/playback_task.h"
#include "APP/tasks/volume/volume_task.h"
#include "APP/tasks/gui/gui_task.h"
#include "APP/ui_cell/ui_cell.h"

#if APP_SDRAM_BENCHMARK_ENABLE
#include "APP/tasks/volume/benchmark/sdram_benchmark.h"

/*
 * Boot 任务（本文件的 create_task）只有 APP_BOOT_TASK_STACK_WORDS = 192 word（768 B，#220 从 128 word 提上来），仍装不下自检：
 * 最深的调用链是 create_task → sdram_benchmark_run（局部 128 B 文本加诊断结构）→ newlib-nano 的 snprintf
 * → _svfiprintf_r → _printf_i → _printf_common → __ssputs_r → memcpy，实测栈帧加起来 Debug 648 B、Release 616 B，
 * 再加一次任务切换最坏要在任务栈上留的约 204 B（Cortex-M7 带 FPU：硬件压栈 104 B 加软件保存 100 B），
 * 需要约 820 至 850 B，超出 768 B。核算过程见 APP/tasks/volume/README.md“Boot 栈核算”。
 * 打开自检之前必须先决定怎么办（加大 Boot 栈，或把自检放到别处），所以这里在编译期拦住，而不是留一个只在打开开关时才
 * 溢出的栈。320 word（1280 B）是按上面的数字给出的最小建议值，不是已经决定的值。
 */
_Static_assert(APP_BOOT_TASK_STACK_WORDS >= 320U,
               "SDRAM self-test in the Boot task needs a larger Boot stack: see APP/tasks/volume/README.md (Boot stack budget)");
#endif

#include <stddef.h>
#include <stdint.h>

#include "Platform/flash/platform_flash.h"
#include "Service/filesystem/filesystem_service.h"
#include "Service/log/log_service.h"
#include "generated/fw_version.h"
#include "main.h"

#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"

/** Service_Log_Post() 的单条正文容量（log_service.c 的 text[128]，含结尾 '\0'）。 */
#define BOOT_LOG_TEXT_CAPACITY 128U

#define BOOT_FW_BASE "FW " FW_VERSION_STRING " " FW_BUILD_TYPE_STRING
#define BOOT_FW_WITH_HOOKS BOOT_FW_BASE " hooks=" FW_HOOKS_STRING

/**
 * @brief  投递启动版本行 `BOOT: FW <版本> <构建类型> hooks=<清单>`。
 * @note   清单（FW_HOOKS_STRING，由根 CMakeLists.txt 按 MP3_HOOK_* 缓存变量生成）列出编入的测试钩子及其值，
 *         全关为 "none"；触摸钩子在调度器之前初始化、没有自己的启动行，同提交不同钩子的固件靠这一行区分。
 *         整行最坏长度：版本串（git describe，约 30 字符含 -dirty）+ 构建类型（至多 14 字符）+ 清单（最坏 109 字符，见根
 *         CMakeLists.txt）会超过 127 字符，此时拆成两行（`FW <版本> <构建类型>` 与 `hooks=<清单>`），信息不丢；
 *         常见情形（0 至 3 个钩子）一行即可。长度比较是编译期常量。
 *         版本只在启动时打印一次，是刚初始化的空消息池里的第一条，不会被其他任务的早期 INFO 挤掉；
 *         失败时静默改投固定短行，板测时日志里出现 "FW unknown" 即说明版本串有问题，诊断行不得阻止播放器启动。
 */
static void log_boot_firmware(void)
{
    if (sizeof(BOOT_FW_WITH_HOOKS) <= BOOT_LOG_TEXT_CAPACITY)
    {
        if (Service_Log_Post(SERVICE_LOG_LEVEL_INFO, "BOOT", BOOT_FW_WITH_HOOKS) != SERVICE_OK)
        {
            (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, "BOOT", "FW unknown");
        }
        return;
    }

    if (Service_Log_Post(SERVICE_LOG_LEVEL_INFO, "BOOT", BOOT_FW_BASE) != SERVICE_OK)
    {
        (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, "BOOT", "FW unknown");
    }
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, "BOOT", "hooks=" FW_HOOKS_STRING);
}

/**
 * @brief  把无符号十进制数追加到文本末尾（不用 snprintf：Boot 栈只有 192 word，装不下它的调用链）。
 * @param[in,out] buffer 文本缓冲，调用者保证容量足够（见 log_flash_boot_reset）。
 * @param[in] used 已写入的字符数。
 * @param[in] value 要追加的数。
 * @return 追加后的字符数。
 */
static size_t append_decimal(char *buffer, size_t used, uint32_t value)
{
    char digits[10];
    size_t count = 0U;

    do
    {
        digits[count++] = (char)('0' + (value % 10U));
        value /= 10U;
    } while (value != 0U);

    while (count != 0U)
    {
        buffer[used++] = digits[--count];
    }

    return used;
}

/**
 * @brief  追加一个字符串字面量（不含结尾 NUL）。
 * @param[in,out] buffer 文本缓冲，调用者保证容量足够。
 * @param[in] used 已写入的字符数。
 * @param[in] text 以 NUL 结尾的待追加文本。
 * @return 追加后的字符数。
 */
static size_t append_text(char *buffer, size_t used, const char *text)
{
    while (*text != '\0')
    {
        buffer[used++] = *text++;
    }

    return used;
}

/**
 * @brief  投一行开机 NOR 复位记录，作 #226 的板测证据。
 * @note   `Platform_Flash_Init()` 在调度器启动前运行，那时日志还不能用，结果由 Platform 缓存、此处补投。
 *         格式 `FLASH: boot reset wip_wait=<毫秒>ms polls=<读到 WIP=1 的次数>[ pre_timeout]`：
 *         `wip_wait` 或 `polls` 非 0 表示开机时撞上了 NOR 内部擦写；`pre_timeout` 表示复位前等不到空闲、直接复位（WARN）。
 *         最长约 55 字符，局部缓冲 64 B。拿不到记录（Platform 没走到复位）就什么也不投。
 */
static void log_flash_boot_reset(void)
{
    Platform_Flash_BootResetInfoTypeDef info;
    char text[64];
    size_t used;

    if (Platform_Flash_GetBootResetInfo(&info) != PLATFORM_OK)
    {
        return;
    }

    used = append_text(text, 0U, "boot reset wip_wait=");
    used = append_decimal(text, used, info.WipWaitMs);
    used = append_text(text, used, "ms polls=");
    used = append_decimal(text, used, info.BusyPolls);
    if (info.PreResetTimedOut)
    {
        used = append_text(text, used, " pre_timeout");
    }

    text[used] = '\0';
    (void)Service_Log_Post(info.PreResetTimedOut ? SERVICE_LOG_LEVEL_WARN : SERVICE_LOG_LEVEL_INFO,
                           "FLASH",
                           text);
}

/**
  * @brief  创建应用运行所需的全部任务，然后删除自身。
  * @param  handle 当前未使用，保留为 FreeRTOS TaskFunction_t 规定的参数。
  * @note   启动分三段：内存准备归本任务（可选的 SDRAM 自检、音频块池与两个信箱、注册表各应用的 `boot_init`，做完才创建用到它们的任务）；
  *         卷启动由 Volume Task 决定时机（它入口先创建 Flash 启动任务，再初始化 SD）；SD 基准在 Volume Task 发卷就绪之前跑。
  *         音频块池、请求信箱、流记录信箱（`audio_reader_boot_init()`）
  *         和各应用的 `boot_init`（`app_table_boot_init()`：音乐的曲库锁与扫描状态（`catalog_boot_init()`，静态互斥量，ARC-23）、
  *         四个界面数据格子、行缓存键表）
  *         在内存准备里创建，早于创建任何任务，所以早于任何任务第一次读写它们（Foreground Task 与 GUI Task 创建即用格子）。
  *         Service_Log 必须先于任意可能调用 Service_Log_Post() 的任务创建。SDRAM 自检在 Log Task 创建之后、
  *         块池初始化和各任务创建之前运行（独占 SDRAM，块池 NOLOAD 段此后才有主，HWD-2）；本任务栈 192 word（#220 从 128 提上来），
  *         自检加 snprintf 的栈深度核算见 `APP/tasks/volume/README.md`，块池与信箱初始化的核算见
  *         `APP/tasks/audio_reader/README.md`。
  *         Audio Reader Task（优先级 3）创建后立即运行到第一次等待：登记卷事件订阅、先比对一次序号、看一次请求信箱，
  *         播放任务此后写请求信箱才有人接。Volume Task 在它之后创建：它发布的卷事件有订阅者，
  *         即使晚于它订阅也不会漏（登记后先比对一次序号）。
  *         Playback Task 优先级 4 高于 Create Task，创建后立即运行到首次阻塞，
  *         完成命令 FIFO、状态信箱与回调注册，早于 GUI Task 发出第一条命令。
  *         它以 xTaskCreateStatic 创建，句柄只用于登记拒绝名单（任务经自身句柄接收通知）。
  *         Foreground Task 优先级 2 高于 Create Task，创建后立即运行：登记卷事件订阅，第一圈不等通知，把各应用的前台 step 各调一遍
  *         （没有需求时什么都不做），所以格子必须已由 `app_table_boot_init()` 准备好。它可以调文件接口，不进拒绝名单。
  *         GUI Task 持续推进 LVGL；SPI DMA 刷新时会由 GUI Service 的 wait callback
  *         阻塞等待传输完成。各任务的栈深度与优先级由 app_config.h 集中配置：播放 4 > 音频读取、卷 3 > 前台、GUI、Log、
  *         Monitor 2 > 后台、Flash 启动 1 > Boot 0。
  *         GUI Task 与 Playback Task 创建后立即登记进 Filesystem 的调用者拒绝名单
  *         （`Service_Filesystem_DenyCaller`）：它们一调用文件接口就在入口断言停机，Release 也保留。
  *         登记发生在创建之后；它们按设计不调用文件接口，所以创建到登记之间不会有调用。
  */
static void create_task(void *handle)
{
    TaskHandle_t playback_task_handle;
    TaskHandle_t gui_task_handle;

    (void)handle;

    if (Service_Log_Init() != SERVICE_OK)
    {
        Error_Handler();
    }

    log_boot_firmware();

    log_flash_boot_reset();

    if (log_task_create() == NULL)
    {
        Error_Handler();
    }

#if APP_SDRAM_BENCHMARK_ENABLE
    /* 内存准备：SDRAM 破坏性自检必须早于任何使用 SDRAM 的任务（Flash 的 FTL 表、块池、曲库）。 */
    sdram_benchmark_run();
#endif

    /* 音频块池（SDRAM NOLOAD 段，晚于可选的 SDRAM 自检）和请求、流记录两个信箱：早于创建音频读取任务和播放任务。 */
    audio_reader_boot_init();

    /* 界面数据格子的锁（静态互斥量）：创建它要进队列发送路径，调用链深，所以由本任务直接调用、放在最浅的位置，
     * 而不是留给注册表 boot_init 里的第一个 ui_cell_init（Boot 栈 192 word，核算见 APP/tasks/volume/README.md“默认构建的 Boot 栈核算”）。 */
    ui_cell_boot_init();

    /* 各应用的内存准备（注册表 boot_init）：音乐的界面数据格子、行缓存键表。晚于可选的 SDRAM 自检（行缓存和组装缓冲在 SDRAM 应用段）、
     * 早于创建前台任务和 GUI 任务（它们创建即用格子）。 */
    app_table_boot_init();

    if (audio_reader_task_create() == NULL)
    {
        Error_Handler();
    }

    if (volume_task_create() == NULL)
    {
        Error_Handler();
    }

    playback_task_handle = playback_task_create();
    if (playback_task_handle == NULL)
    {
        Error_Handler();
    }
    Service_Filesystem_DenyCaller(playback_task_handle);

    /* 前台任务（优先级 2）：栈在 AXI 新段，静态创建。可以调文件接口（不进拒绝名单），但只调 SD 卷，不碰 Flash 卷（ARC-26）。
     * 创建后立即运行到第一次阻塞：登记卷事件订阅，把各应用的前台 step 各调一遍。 */
    if (foreground_task_create() == NULL)
    {
        Error_Handler();
    }

    if (monitor_task_create() == NULL)
    {
        Error_Handler();
    }
    gui_task_handle = gui_task_create();
    if (gui_task_handle == NULL)
    {
        Error_Handler();
    }
    Service_Filesystem_DenyCaller(gui_task_handle);

    /* 后台任务（优先级 1）：栈在 AXI 新段，静态创建。可以调文件接口，不进拒绝名单。入口拼作业表（回收、曲库扫描，钩子打开时再加
     * 压力钩子）、登记卷事件订阅，第一圈调一遍所有作业；钩子打开时它在入口投 HOOK 启动日志（Log Task 此时已创建）。 */
    if (background_task_create() == NULL)
    {
        Error_Handler();
    }

    vTaskDelete(NULL);
}

/**
  * @brief  创建 Create Task 并启动 FreeRTOS 调度器。
  * @note   调度器正常运行后不会返回。若返回，通常表示空闲任务创建失败或内核
  *         堆不足；此时直接进入 CubeMX 的 Error_Handler()。
  */
void app_task_start(void)
{
    if (xTaskCreate(create_task,
                    APP_BOOT_TASK_NAME,
                    APP_BOOT_TASK_STACK_WORDS,
                    NULL,
                    APP_BOOT_TASK_PRIORITY,
                    NULL) != pdPASS)
    {
        Error_Handler();
    }

    vTaskStartScheduler();
    Error_Handler();
}
