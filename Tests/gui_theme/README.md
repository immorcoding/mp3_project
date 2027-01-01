# GUI 调色板主机测试

本目录验证四个阅读角色在日夜间的 RGB 及独立切换，另验五个系统调色板角色（Accent/Ink/Muted/Wash/Ground）在 Default/Solid 下的 RGB、越界角色、上电外观索引，以及壁纸/毛玻璃标志。只编译 `Service/gui/theme/gui_service_theme.c`，不链接 LVGL、FreeRTOS、HAL 或共享 style。Host PASS 不证明真机 RGB565 取色与壁纸显隐。

从仓库根目录运行：

```powershell
./scripts/test-host.ps1 -Module gui_theme
```
