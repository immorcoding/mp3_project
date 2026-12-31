# 书架主机测试

`./scripts/test-host.ps1 -Module books` 用假卷与目录驱动真实 [Books 应用](../../APP/apps/books/README.md) 的 Boot、后台和前台步骤，以生产格子作为 GUI 交接边界。FreeRTOS、周期计数器和日志使用共用桩。

- 无卡、空目录、八层子目录中的单本、混合大小写扩展名、非 TXT、30 与 31 本、逆序插入、同名不同目录、限额之后仍保留排序靠前的书。
- 每步至多一次目录调用，检测闲置时句柄释放。覆盖槽位忙、根目录缺失、卷没变但读取失败、关闭时连续换卡、拔卡。
- 同名两书请求按路径独立核对，过期卷的选书不发布。

[真实 FatFs 内存盘](../filesystem_locator/README.md) 另验缺目录映射。[模拟器](../../Tools/gui_simulator/README.md) 另验真实 LVGL 触摸和展示。单线程不能证明板上的争锁、吞吐、栈水位或听感。
