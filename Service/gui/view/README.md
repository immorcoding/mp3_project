# GUI View Module

`view/` 是 GUI Service 的私有界面层：手写创建全部 Screen 的对象树与静态样式，并把行为 Module 需要的对象发布为句柄。它取代了原 SquareLine 导出的 `GUI/`（ADR-0016）。APP、其他 Service 不得包含本目录的头文件。

## 职责

- 创建 Boot、BootReveal、Lock、Main 四个 Screen 并加载 Boot；创建前装上 LVGL basic theme 作为默认样式基线。
- 静态样式（尺寸、对齐、Flex、圆角、Padding、Opa、字体）直接写在对象上；**颜色只按调色板角色引用** `theme/` 的共享 style（`service_gui_theme_style_add()`），不写死 RGB。
- 发布 `Service_GUI_ViewTypeDef` 句柄（`service_gui_view_get()`）；Boot 切走后被 LVGL 删除，句柄回到 NULL。
- 屏幕自身的局部交互可以留在本层：Lock 的上滑解锁淡出到 Main、解锁提示呼吸动画。
- 默认壁纸：`gui_service_view_wallpaper.c` 是描述符；`gui_service_view_wallpaper_region.c` 在固件 SDRAM 资源区预留像素（沿用原输入段名，链接脚本不变），由 Service/resource 从资源包装入。模拟器不编译 region 文件，由替身提供像素。

不负责：跨屏时序（boot/）、分页吸附与圆点动画（main/pager）、Queue 行（main/queue）、事件到命令的转换（main/transport、main/queue）、曲名文本与长文本模式（main/title）、毛玻璃（main/background）、外观切换（theme/、`gui_service.c`）。

## 文件

| 文件 | 内容 |
| --- | --- |
| `gui_service_view.c / .h` | 句柄类型、创建顺序（basic theme → Boot/BootReveal → Main → Lock）、壁纸入口 |
| `gui_service_view_screens.h` | 各 Screen 构建函数，仅本目录内部使用 |
| `gui_service_view_boot.c` | Boot（壁纸根背景、启动环 Arc、LOADING）与 BootReveal（清晰壁纸） |
| `gui_service_view_lock.c` | Lock：时间、日期、电量、解锁提示与 Home 指示条；上滑解锁与呼吸提示 |
| `gui_service_view_main.c` | Main 外壳：状态栏 5%、横向分页视口 85%（Settings 0% / Music 100% / Books 200%）、圆点 10% |
| `gui_service_view_music.c` | Music 标签视图（20 px 标签栏）：Now Playing 按 GUI-27 分四组——唱盘 / 曲名与歌手 / 进度条与时间 / 三键，各元素都是标签页的直接子对象、用内容区像素坐标定位（时间 Label 以 `TOP_MID` 水平居中，其余左上对齐），不用百分比或 translate。取值集中在 `gui_service_config.h` 的 `SERVICE_GUI_MUSIC_LAYOUT_*`，`service_gui_view_music_solve_layout()` 由它们、字体与 Playing 内容区尺寸推出组间距 S、唱盘直径 D、各元素 Y 及唱盘、主键、下一首的 X（4S + 4 + D + 30 + 17 + 44 = H；当前 H = 249 → S = 8、D = 122）。曲名、歌手与时间的完整字形范围不手填：求解时按字体行高、基线扫描参考字形（曲名、歌手 `Hdg`，时间为数字与 `:/-`）的 `ofs_y`、`box_h` 推出，Noto 12 为 Label 内第 3 行起 13 行、Montserrat 10 为第 1 行起 9 行；回退 Montserrat 12 时为第 2 行起 13 行，自动重排。创建 Now Playing 时记一条 INFO `Now Playing ink: …` 写明推出值。横向内容列宽 192（`SERVICE_GUI_MUSIC_LAYOUT_COLUMN_WIDTH`）给进度条与两侧键外沿。唱盘：D×D 透明裁切容器内放 144 见方 Image（main/vinyl 按 144 校验与合成），`lv_img` zoom ⌈D·256/144⌉ = 217，底图不动。曲名、歌手：宽 192（`SERVICE_GUI_MUSIC_TITLE_WIDTH`，在内容列内居中）、高为曲目元数据字体行高（Noto 12 为 16，不可用时 Montserrat 12）、Ink 底透明，盒子上沿 = 完整字形上沿 − 推出的字形首行；歌手 Opa 180、`LONG_DOT`，文本都由 main/title 写入。进度条宽 192、高 4；时间 Montserrat 10 居中；三键侧键 36、主键 44，共用中线，侧键外沿对齐进度条两端，播放三角形右移 1 px 光学居中（main/transport 随 PLAY/PAUSE 切换重设）；侧键图标实测加权质心偏圆心上一首 (+0.48, −0.15)、下一首 (+0.18, −0.15) px，不移。Queue 竖向 Flex 容器、Library 空页；Tabview 内部 Content 透明且不可滚动 |
| `gui_service_view_wallpaper*.{c,h}` | 默认壁纸尺寸、描述符与固件像素区 |
| `gui_service_view_settings.c` | Settings 页 A 版分组直达卡片：单一纵向滚动容器（横向滚动链冒泡至 pager）、页头（`Settings` + 默认隐藏 `Session only`）与 `Display & Audio`、`Custom Keys`、`About` 三张 `Wash` 半透明圆角卡；全英文 ASCII 与 `LV_SYMBOL_*`（内建 Montserrat 10/12/14/16），全点按无横滑条，动态文本与高亮由 `main/settings/` 写入 |

视觉规范与页面层级以 [docs/shape/gui.md](../../../docs/shape/gui.md) 为准；界面每推进一步先更新该文档。

## 修改流程

1. 先在 `docs/shape/gui.md` 记下要改的层级、相对位置或样式。
2. 改本目录代码；颜色用角色，不加新的 RGB 字面量；新增需要被行为 Module 访问的对象时加到句柄结构体。
3. 跑 `./Tools/gui_simulator/run-scenarios.ps1`。哈希变化时打开 `build/gui_simulator/shots/<场景>/` 的截图确认，确属有意再 `-Update` 并在提交说明写明原因；必要时新增场景覆盖新界面。
4. 编译固件并上板确认（`hw:pending`）。
