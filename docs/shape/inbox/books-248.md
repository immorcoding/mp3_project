# Inbox: books-248

- 2027-01-01 · gui/ownership · cite · GUI-4 · 对照 909890a9 逐帧审阅。原 418 帧不动，新增 17 帧覆盖同曲播放中跨应用阅读、目录和保存，另验拔插与续读。虚拟时钟逐拍检测控制中断，实机音频连续性留给 #249。
- 2027-01-01 · diagnostics/logging · friction · DIAG-3 · Books 并发扫描、打开、完整字号回退、索引、恢复故障及写入合计按 11 行核算。原有同批 34 行，加 Flash 压力钩子 3 行和至少 8 块余量，Service Log 池由 45 增至 56 块。LVGL 堆峰值复用每 5 秒 GUI 最长帧一行。实际日志丢失仍看 Health。请在 writer branch 更新池深和公式。
- 2027-01-01 · harness/verification · cite · HAR-11 · 板测样本生成器同时供 Books 主机测试读取，路径变化应选中 board_test_card 和 books。
