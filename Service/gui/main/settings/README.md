# GUI Main Settings Submodule

`Service/gui/main/settings/` 是 Settings 内容页在 `Service/gui/` 层的私有行为子模块，只经 `Service_GUI_ViewSettingsTypeDef` 句柄访问 `view/gui_service_view_settings.c` 创建的对象树（GUI-1），不包含任何 APP 头文件。

## 职责

- `service_gui_main_settings_prepare()`：绑定 `Appearance`、`Volume`（`-` / `+` 及 10 格分段柱）、`Auto-Lock` 四联胶囊与 `Custom Keys` 三行 `‹ / 动作名 / ›` 步进器的点按回调，向 `gui_service_input` 单槽投递 `SERVICE_GUI_INPUT_SETTINGS_*` 命令；按默认纯显示参数初始化回显文案、胶囊高亮、音量柱与 `About` 占位符。
- `service_gui_main_settings_apply()`：按调用方传入的 `Service_GUI_SettingsStateTypeDef` 刷新页头 `Session only` 徽标可见性、`Appearance` 胶囊与文案、`Volume` 百分比与 10 格分段柱点亮状态、`Auto-Lock` 四联胶囊与文案，以及 `Custom Keys` 三行动作名。
- `service_gui_main_settings_apply_about()`：按调用方传入的 `Service_GUI_SettingsAboutTypeDef` 刷新 `About` 卡片 5 行只读文本，并依据 `internal_flash_accent` 切换 `Internal Flash` 右值在 `Accent` 强调色与 `Ink` 之间的调色板角色。
