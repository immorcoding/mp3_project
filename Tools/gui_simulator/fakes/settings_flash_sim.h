/**
  ******************************************************************************
  * @file    settings_flash_sim.h
  * @brief   GUI 模拟器的假机内盘卷与内存文件系统替身（驱动真实 Settings 双槽持久化）。
  ******************************************************************************
  */

#ifndef SETTINGS_FLASH_SIM_H
#define SETTINGS_FLASH_SIM_H

#include <stdbool.h>

void settings_flash_sim_init(bool flash_available, bool seed_saved_settings);

#endif /* SETTINGS_FLASH_SIM_H */
