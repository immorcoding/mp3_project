/**
  ******************************************************************************
  * @file    settings_foreground.h
  * @brief   设置应用的前台任务单步入口（注册表 foreground_step）。
  ******************************************************************************
  */

#ifndef SETTINGS_FOREGROUND_H
#define SETTINGS_FOREGROUND_H

#include <stdint.h>

void settings_foreground_boot_init(void);
uint32_t settings_foreground_step(void);

#endif /* SETTINGS_FOREGROUND_H */
