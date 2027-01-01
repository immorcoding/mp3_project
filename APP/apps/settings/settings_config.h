/**
  ******************************************************************************
  * @file    settings_config.h
  * @brief   系统设置应用的私有固定配置：内存段、音量分段、自动锁屏、按键队列、日志合并、前台采样与双槽持久化。
  ******************************************************************************
  */

#ifndef SETTINGS_CONFIG_H
#define SETTINGS_CONFIG_H

/* settings_store.c、settings_about.c、settings_keys.c、settings_foreground.c、settings_persistence.c、gui/gui_settings.c */
#define SETTINGS_AXI_SECTION              ".app_axi_ram"  /* 快照、按键队列与跨任务短锁格子所在 AXI 段（NOLOAD，boot_init 整块清零）。 */
#define SETTINGS_SDRAM_SECTION            ".apps_sdram"   /* 应用运行时、前台与后台持久化状态所在 SDRAM 段（NOLOAD，boot_init 整块清零）。 */

/* settings_store.c、gui/gui_settings.c */
#define SETTINGS_VOLUME_SEGMENTS          (10U)           /* 音量分段柱格数（第 1..10 格对应 10%..100%）。 */

/* settings_store.c */
#define SETTINGS_VOLUME_SEGMENT_PERCENT   (10U)           /* 单个音量分段代表的百分比步幅。 */
#define SETTINGS_AUTOLOCK_1_MIN_MS        (60000U)        /* 自动锁屏 1 分钟档位超时，单位毫秒。 */
#define SETTINGS_AUTOLOCK_3_MIN_MS        (180000U)       /* 自动锁屏 3 分钟档位超时，单位毫秒。 */
#define SETTINGS_AUTOLOCK_5_MIN_MS        (300000U)       /* 自动锁屏 5 分钟档位超时，单位毫秒。 */

/* gui/gui_settings.c */
#define SETTINGS_LOG_SETTLE_MS            (500U)          /* 音量、自动锁屏与按键绑定连续调节时的停稳日志合并窗口，单位毫秒（避免连按刷爆消息池）。 */

/* gui/gui_settings.c、settings_persistence.c */
#define SETTINGS_LOG_LINE_BYTES           (128U)          /* 单条 SETTINGS 日志文本缓冲容量（含结尾 NUL），与 Service Log 对齐。 */

/* settings_keys.c */
#define SETTINGS_KEY_QUEUE_CAPACITY       (8U)            /* 自定义按键无锁事件队列深度（须为 2 的幂）。 */

/* settings_foreground.c */
#define SETTINGS_TEMP_SAMPLE_PERIOD_MS    (2000U)         /* Settings 页前台可见时的低频 MCU 结温采样周期，单位毫秒。 */
#define SETTINGS_TEMP_BUSY_RETRY_MS       (20U)           /* 结温 ADC 正忙（Monitor 采样中）时的短重试延迟，单位毫秒。 */
#define SETTINGS_CELL_LOCK_RETRY_MS       (1U)            /* 需求格锁忙未读到时的前台重试延迟，单位毫秒（ARC-24）。 */

/* settings_persistence.c */
#define SETTINGS_SLOT_A_PATH              "SETTINGA.DAT"  /* 机内盘根目录双槽文件 A（相对路径，禁带盘符与前导斜杠）。 */
#define SETTINGS_SLOT_B_PATH              "SETTINGB.DAT"  /* 机内盘根目录双槽文件 B（相对路径，禁带盘符与前导斜杠）。 */
#define SETTINGS_RECORD_MAGIC             (0x5445534DU)   /* 记录头小端魔数 "MSET"。 */
#define SETTINGS_RECORD_VERSION           (1U)            /* 当前双槽持久化记录结构版本号。 */
#define SETTINGS_RECORD_BYTES             (32U)           /* 固定长度单条持久化记录字节数（含 4 B CRC32）。 */
#define SETTINGS_SAVE_SETTLE_MS           (500U)          /* 连续修改后的停稳合并落盘窗口，单位毫秒。 */
#define SETTINGS_BUSY_RETRY_MS            (10U)           /* 文件接口返回 SERVICE_BUSY 时的延后重试间隔，单位毫秒（ARC-27）。 */
#define SETTINGS_CREATE_BUSY_MAX_RETRIES  (3U)            /* SAVE_OPEN_CREATE 遇 SERVICE_BUSY 的最大重试次数，防已有槽误入 CREATE_NEW（FR_EXIST）死循环。 */

#endif /* SETTINGS_CONFIG_H */
