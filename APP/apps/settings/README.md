# 设置应用（Settings）

设置是注册表 `APP/apps/app_table.c` 中的第二个应用，负责维护跨重启保留的**系统设置**（外观、系统音量、自动锁屏档位与三路自定义物理按键绑定）并驱动主界面左侧的 A 版分组卡片页面。架构决定见 [ADR-0027](../../../docs/adr/0027-system-settings-persistence-and-snapshot-seam.md) 与 [应用接入约定](../README.md)。

## 公开只读快照白名单（ARC-23）

- `settings_snapshot.h` 是本应用唯一允许被其他应用 `#include` 的头文件（已在 `scripts/check-layer-includes.ps1` 登记精确白名单，本目录其余头文件仍被跨应用包含检查拦截）。
- 导出强类型枚举 `Settings_AppearanceTypeDef`、`Settings_AutoLockTypeDef`、`Settings_KeyActionTypeDef`、值结构体 `Settings_SnapshotTypeDef` 与线程安全只读查询函数 `Settings_SnapshotRead(Settings_SnapshotTypeDef *snapshot)`。
- 本头不暴露内部锁句柄、文件令牌或界面交接单元，只做纯值拷贝。

## 目录与文件

- `settings_snapshot.h`：跨模块只读快照公开契约与取值边界常量。
- `settings_config.h`：私有固定配置（链接段名、音量分段参数、防刷屏停稳日志窗口与单行日志容量）。
- `settings_store.h` / `settings_store.c`：快照存储（放 `.app_axi_ram`，NOLOAD，`settings_boot_init()` 清零写默认并创建静态互斥量）及音量夹紧、分段换算与外观到 `SERVICE_GUI_THEME_*` 的显式枚举映射（`SETTINGS_APPEARANCE_SOLID = 0` → `SERVICE_GUI_THEME_SOLID = 1U`，`SETTINGS_APPEARANCE_DEFAULT = 1` → `SERVICE_GUI_THEME_DEFAULT = 0U`，严禁直接强转）。
- `settings_app.h` / `settings_app.c`：注册表 `boot_init` 入口 `settings_boot_init()`。
- `gui/gui_settings.h` / `gui/gui_settings.c`：GUI 分区（注册表 `gui_init` / `gui_step` 及供模拟器键盘 `T` 键复用的 `gui_settings_toggle_appearance()`）；运行时状态放 `.apps_sdram`（NOLOAD，`gui_settings_init()` 完整清零）。不阻塞、不碰文件接口、不使用 LVGL。
- `settings_foreground.h` / `settings_foreground.c`：注册表 `foreground_step` 入口（当前返回 `FOREGROUND_WAIT_FOREVER`，为后续只读本机信息与结温采样预留）。
- `settings_background.h` / `settings_background.c`：注册表 `background_step` 入口（当前返回 `BACKGROUND_WAIT_FOREVER`，为后续 Flash 双槽持久化预留）。

## 防刷屏诊断日志（`SETTINGS`）

- 静态 tag 为 `"SETTINGS"`（`DIAG-1`）。
- 外观切换：仅在实际切换成功时输出单条 `INFO`（`Appearance -> Default` / `Appearance -> Solid`）；重复点按当前外观不调用 `Service_GUI_ThemeApply()`，也不输出日志。
- 系统音量：界面点击 `-` / `+` 或 10 格分段柱当圈立即更新 `Settings_SnapshotRead()` 与视图；连续调节在 `SETTINGS_LOG_SETTLE_MS`（500 ms）停稳窗口内合并为单条 `INFO`（`Volume -> <N>%`），边界夹紧无变化或窗口内净变化为 0 时不输出日志。

## 编译期依赖与验证

- 依赖：`Service/gui/gui_service.h`、`Service/log/log_service.h`、`APP/tasks/foreground/foreground_task_config.h`、`APP/tasks/background/background_task_config.h`、FreeRTOS 静态互斥量与 tick。
- 主机行为测试：`Tests/settings/`（`set_app_tests`）。
- 界面像素回归：`Tools/gui_simulator/`（`settings_*` 与 `pager` 场景）。
