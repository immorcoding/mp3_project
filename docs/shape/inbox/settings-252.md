# Inbox: settings-252

- 2027-01-02 · gui/ownership · cite · GUI-3 · Settings 页在修改手写界面前记录定稿 A 版分组直达卡片设计：置于 Main 左页，单一纵向滚动容器内排布页头（`Settings` + 默认隐藏的 `Session only` 胶囊）与 `Display & Audio`、`Custom Keys`、`About` 三张 `Wash` 半透明圆角卡片；全英文 ASCII 与 `LV_SYMBOL_*` 控件（仅用内建 Montserrat 10/12/14/16），全点按无横拖滑条，横向滚动链冒泡至主界面分页器；不建离屏毛玻璃缓冲、不改顶部状态栏与调色板角色枚举（#251、#252）。
- 2027-01-02 · architecture/apps · proposed · ARC-23 的跨应用只读白名单已落地为 `APP/apps/settings/settings_snapshot.h`（由 `scripts/check-layer-includes.ps1` 与自测精确放行，Settings 其余内部头仍被拦截）；`APP/apps/app_table.c` 接入 `settings` 应用行，全部静态状态放 `.app_axi_ram` / `.apps_sdram` 并在 `settings_boot_init()` 清零初始化（#252、ADR-0027）。
- 2027-01-02 · gui/ownership · cite · GUI-4 · #252 填充 Settings 页真实 A 版分组卡片后，既有 42 个场景仅 `pager/settings`（`9a36049b -> 48da3033`，52308 像素）变化，其余 41 个场景与 `pager` 其余 6 帧逐像素不变；逐帧目视核对“基线 | 当前 | 差异掩膜”拼图及新增 `settings_navigation`、`settings_appearance`、`settings_volume`、`settings_font_fallback` 全部截图，确认状态栏/分页圆点零偏移、Solid/Default 对比清晰、纵横滑无冲突、音量 0%/10%/55%/60%/100% 准确、无字库回退零缺字。
- 2027-01-02 · routes · route · `APP/apps/*/` 补入设置应用入口 `APP/apps/settings/README.md`（系统设置只读快照、GUI 分区与前后台入口），`Service/gui/main/` 补入 `settings/` 行为子模块（#252）。
