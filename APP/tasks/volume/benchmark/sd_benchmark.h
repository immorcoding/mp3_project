/**
  ******************************************************************************
  * @file    sd_benchmark.h
  * @brief   卷任务 内部的 SD 文件系统读写测速入口。
  ******************************************************************************
  */

#ifndef APP_SD_BENCHMARK_H
#define APP_SD_BENCHMARK_H

#include "APP/app_config.h"
#if APP_SD_BENCHMARK_ENABLE

#include <stdbool.h>

bool sd_benchmark_run(void);

#endif /* APP_SD_BENCHMARK_ENABLE */

#endif /* APP_SD_BENCHMARK_H */
