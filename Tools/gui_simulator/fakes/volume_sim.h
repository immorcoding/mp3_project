/**
  ******************************************************************************
  * @file    volume_sim.h
  * @brief   GUI 模拟器的假卷状态与容量快照控制入口（不进入生产固件）。
  ******************************************************************************
  */

#ifndef VOLUME_SIM_H
#define VOLUME_SIM_H

#include <stdbool.h>

void volume_sim_init(bool flash_mounted);

#endif /* VOLUME_SIM_H */
