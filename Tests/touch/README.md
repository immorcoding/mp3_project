# 触摸读点失败恢复主机测试

本目录验证 HWD-7（#224）里两块不依赖 HAL 的逻辑：

- `touch_fault_counting_and_disable`（`Platform/touch/platform_touch_fault.c`）：单次失败判重试、随后读成功报告恢复（带首次失败的总线错误种类与连续失败次数）；按时间停用（用户 2026-12-14 决定）：每 16 ms 一次的快速失败到 1008 ms（第 64 次）才停用，每 116 ms 一次的超时类失败次数少但到 1044 ms（第 10 次）即停用，停用报告带次数与毫秒；停用后不再重试、迟到的成功也不撤销；读成功清零并重新计时；毫秒计数 32 位回绕时仍按经过时长判定；一轮故障只报告一次首次失败，取走报告即清空。
- `ft6x36_clear_read_error`（`Components/ft6x36/ft6x36.c`，假 PortOps）：读点失败后 Device 拒绝再读；`FT6X36_ClearReadError()` 后不重新初始化芯片即可读到坐标；从未初始化、初始化失败时清除被拒、读点仍不访问总线。

期望值来自 HWD-7 与 spec #230 的决定，不是从实现反推。

保真边界：不链接 HAL、FreeRTOS、LVGL。Host PASS 不证明 `platform_touch.c` 的装配（失败后真的调用 I2C 重置与清除、HAL 错误码在重置前读取、停用后不再访问 I2C）、`HAL_I2C_DeInit`/`HAL_I2C_Init` 在真机上能让总线恢复、GUI Service 的日志行与节拍，也不证明 HAL 毫秒时基传得对；这些靠板测 T1–T3。

从仓库根目录运行：

```powershell
./scripts/test-host.ps1 -Module touch
```
