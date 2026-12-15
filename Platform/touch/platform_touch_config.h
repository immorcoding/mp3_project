/**
  ******************************************************************************
  * @file    platform_touch_config.h
  * @brief   当前 PCB 的 FT6X36 触摸装配参数。
  ******************************************************************************
  */

#ifndef PLATFORM_TOUCH_CONFIG_H
#define PLATFORM_TOUCH_CONFIG_H

/* platform_touch.c */
#define PLATFORM_TOUCH_I2C_ADDRESS_7BIT  0x38u  /* 当前触摸模组的 7-bit I2C 从机地址；HAL 左移一位仅由 Adapter 处理。 */
#define PLATFORM_TOUCH_I2C_PROBE_TRIALS  5u     /* 启动阶段允许的 I2C 应答尝试次数。 */
#define PLATFORM_TOUCH_I2C_TIMEOUT_MS    100u   /* 单次触摸 I2C 探测或寄存器访问的同步超时，单位为毫秒。 */

/* platform_touch.c：读点失败恢复（HWD-7）。 */
#define PLATFORM_TOUCH_FAULT_DISABLE_MS  1000u  /* 从连续读失败的第一次起计时，持续满此毫秒数才停用（用户 2026-12-14 决定按时间算，与失败快慢无关）；任何一次读成功重新计时。 */

/*
 * 故障注入测试钩子（#224，板测 T1/T2）：默认关闭；只允许 Debug，打开方式为 configure 时
 * `cmake --preset firmware-debug -DMP3_HOOK_TOUCH_FAULT=<模式>`，关掉要显式 `-DMP3_HOOK_TOUCH_FAULT=0`。
 * 注入的失败不访问 I2C，按总线错误 INJECTED 走真实的丢帧、重置 I2C、计数与日志路径；
 * 代码写成 if (宏 == 模式)，默认构建也编译（DIAG-7）。
 *   0：关闭。
 *   1：单次失败：每 PLATFORM_TOUCH_HOOK_FAULT_SINGLE_EVERY 次读点注入一次失败（T1）。
 *   2：连续失败：第 PLATFORM_TOUCH_HOOK_FAULT_CONTINUOUS_AFTER 次读点起每次都失败，满 1 s 停用（T2）。
 */
#ifndef PLATFORM_TOUCH_HOOK_FAULT
#define PLATFORM_TOUCH_HOOK_FAULT                   0u    /* 注入模式，默认 0（关闭）；各模式含义见上方注释。 */
#endif
#define PLATFORM_TOUCH_HOOK_FAULT_SINGLE_EVERY      375u  /* 模式 1 的注入间隔，单位为读点次数：375 × 16 ms ≈ 6 s，1 min 约 10 次。 */
#define PLATFORM_TOUCH_HOOK_FAULT_CONTINUOUS_AFTER  625u  /* 模式 2 的起点，单位为读点次数：GUI 开始读点后约 10 s，之后满 PLATFORM_TOUCH_FAULT_DISABLE_MS 停用。 */

#endif /* PLATFORM_TOUCH_CONFIG_H */
