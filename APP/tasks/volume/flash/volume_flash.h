/**
 ******************************************************************************
 * @file    volume_flash.h
 * @brief   Flash 卷的启动流程：执行器初始化、可选基准、挂载、发布卷就绪。
 *
 * @details
 *          `volume_flash_boot()` 是流程本身（纯粹的 Service 调用加日志加发事件，主机可测）；
 *          `volume_flash_task.c` 把它包成一次性的 Flash 启动任务：卷任务创建它、不等它，优先级 1（#220 从 2 降到 1，与后台任务同级），
 *          约 4 KiB 静态栈放 AXI 新段，跑完在自删前打一行栈水位。这样 `MountFlash`（实测 3.3 至 8.3 s）
 *          不在卷任务的调用栈里跑，插拔卡不用等它（STOR-9）。
 *
 *          挂载失败只记日志、不发卷事件。空盘初始化与布局切换由独立的离线操作完成。
 ******************************************************************************
 */

#ifndef VOLUME_FLASH_H
#define VOLUME_FLASH_H

#include <stdbool.h>

#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"

bool volume_flash_boot(void);
TaskHandle_t volume_flash_task_create(void);

#endif /* VOLUME_FLASH_H */
