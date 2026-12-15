# Inbox: retro-boothooks

- 2026-12-15 · diagnostics · cite · DIAG-7 · 启动行 `BOOT: FW <版本> <构建类型> hooks=<清单>` 现在列出编入的全部 `MP3_HOOK_*` 测试钩子及其值（如 `hooks=touch_fault:2,flash_pressure:1+floor=300+mib=16`，全关与发布构建恒为 `hooks=none`），清单在 configure 时由缓存变量生成，与版本串同一个生成头（`FW_HOOKS_STRING`）。这回答了“初始化早于调度器的模块没有 `HOOK: … ON` 启动行”的 friction（`fix-0.10.1-review` inbox、2026-12-14 条）：同提交、不同钩子的固件（如 `TOUCH_FAULT=1` 与 `=2`）靠这一行区分，不必再靠首条故障行里的 `bus=INJECTED`。起因：0.10.1 板测（PR #231）两个同提交不同钩子的固件启动日志一模一样，用户误留了错的固件 10 次复位。整行超过 127 字符（Service_Log_Post 上限）时 `hooks=…` 拆成紧随的第二行。
