# GUI 模拟器（Windows host，MinGW-w64 + SDL2）
#
# 在 PC 上运行真实的 LVGL v8.3.11 与 Service/gui（含手写界面 view/），
# 只把 Platform LCD、Platform Touch 与 FreeRTOS 任务通知替换为 SDL 替身，
# 并以假音乐前台流程、假播放后端与假日志替换 APP 音乐分区的依赖。
# 本工程独立于固件构建，不进入目标固件。

cmake_minimum_required(VERSION 3.22)

project(gui_simulator LANGUAGES C)

if(NOT CMAKE_C_COMPILER_ID STREQUAL "GNU" OR NOT WIN32)
    message(FATAL_ERROR "gui_simulator 目前只支持 Windows 上的 MinGW-w64 GCC")
endif()

set(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")
cmake_path(NORMAL_PATH REPO_ROOT)

# ---------------------------------------------------------------------------
# SDL2：libsdl-org 官方 MinGW 开发包，固定版本与 SHA256（与 GitHub Release 公布值一致）
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(sdl2_mingw
    URL https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.tar.gz
    URL_HASH SHA256=83a5d74012311edc3c0d40ea6faecbe57ad692aa033fa5dc273cc937e3938ff2
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(sdl2_mingw)

set(SDL2_ROOT "${sdl2_mingw_SOURCE_DIR}/x86_64-w64-mingw32")

add_library(sdl2_sim INTERFACE)
target_include_directories(sdl2_sim INTERFACE "${SDL2_ROOT}/include/SDL2")
target_link_libraries(sdl2_sim INTERFACE
    mingw32
    "${SDL2_ROOT}/lib/libSDL2main.a"
    "${SDL2_ROOT}/lib/libSDL2.dll.a"
)

# ---------------------------------------------------------------------------
# LVGL：直接编译 vendor 源码；配置经 sim_lv_conf.h 包装产品 lv_conf.h，
# 只覆盖 host 无法使用的选项（DMA2D、链接段属性）。
# ---------------------------------------------------------------------------
file(GLOB_RECURSE LVGL_SOURCES CONFIGURE_DEPENDS
    "${REPO_ROOT}/Middlewares/Third_Party/LVGL/src/*.c"
)

add_library(lvgl_sim STATIC ${LVGL_SOURCES})
target_include_directories(lvgl_sim PUBLIC
    "${CMAKE_CURRENT_LIST_DIR}/config"
    "${REPO_ROOT}"
    "${REPO_ROOT}/Middlewares/Third_Party/LVGL"
    "${REPO_ROOT}/Middlewares/Third_Party/LVGL/src"
)
target_compile_definitions(lvgl_sim PUBLIC LV_CONF_PATH=sim_lv_conf.h)
target_compile_options(lvgl_sim PRIVATE -w)

# ---------------------------------------------------------------------------
# 模拟器本体：真实 Service/gui + 真实 APP 音乐分区 + SDL 与假后端替身（fakes/）
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SERVICE_GUI_SOURCES CONFIGURE_DEPENDS
    "${REPO_ROOT}/Service/gui/*.c"
)
# 壁纸像素区只在固件中由链接脚本放进 SDRAM 资源区；模拟器由 fakes/resource_sim.c 提供。
list(FILTER SERVICE_GUI_SOURCES EXCLUDE REGEX "gui_service_view_wallpaper_region\\.c$")

# Service/gui/font 的解码器用 ResourcePack Component 定位 bin 分段，模拟器链接真实的 Component（不是替身）。
file(GLOB RESOURCE_PACK_SOURCES CONFIGURE_DEPENDS
    "${REPO_ROOT}/Components/resource_pack/*.c"
)

# 真实的 APP 应用注册表与音乐 GUI 分区；分区依赖的音乐前台流程（注册表的 foreground_step、boot_init）由
# fakes/music_sim.c 提供，播放合同由 fakes/playback_sim.c 提供，Service Log 由
# fakes/log_sim.c 提供。sim_main.c 和产品 gui_task.c 一样遍历 app_table。
file(GLOB APP_GUI_MUSIC_SOURCES CONFIGURE_DEPENDS
    "${REPO_ROOT}/APP/apps/app_table.c"
    "${REPO_ROOT}/APP/apps/music/gui/*.c"
)
# 假音乐前台流程的曲目显示名经真实的提取纯函数产生（与前台流程同一实现）；格子定义、`ui_cell`（含持锁统计）、
# 显示延迟汇总和翻页钩子都编译真实代码，只有音乐前台流程由 fakes/music_sim.c 代替（注册表的 foreground_step 与 boot_init）。
list(APPEND APP_GUI_MUSIC_SOURCES
    "${REPO_ROOT}/APP/apps/music/catalog/catalog_name.c"
    "${REPO_ROOT}/APP/apps/music/music_app.c"
    "${REPO_ROOT}/APP/apps/music/music_cells.c"
    "${REPO_ROOT}/APP/apps/music/music_display_stats.c"
    "${REPO_ROOT}/APP/apps/music/music_hook_pageturn.c"
    "${REPO_ROOT}/APP/apps/app_table_boot.c"
    "${REPO_ROOT}/APP/apps/settings/settings_about.c"
    "${REPO_ROOT}/APP/apps/settings/settings_app.c"
    "${REPO_ROOT}/APP/apps/settings/settings_background.c"
    "${REPO_ROOT}/APP/apps/settings/settings_foreground.c"
    "${REPO_ROOT}/APP/apps/settings/settings_keys.c"
    "${REPO_ROOT}/APP/apps/settings/settings_persistence.c"
    "${REPO_ROOT}/APP/apps/settings/settings_store.c"
    "${REPO_ROOT}/APP/apps/settings/gui/gui_settings.c"
    "${REPO_ROOT}/APP/ui_cell/ui_cell.c"
    "${REPO_ROOT}/APP/ui_cell/ui_cell_stats.c"
)

# 字体资源：把板上同一份 lv_font_conv bin 在构建期原样生成为字节数组（不入库），
# 由 fakes/resource_sim.c 拷入与固件同名的 FONT 区，等同 Resource Service 安装完成。
set(SIM_FONT_BIN "${REPO_ROOT}/Resources/fonts/noto_sans_cjk_sc_12_4bpp.bin")
set(SIM_FONT_BIN_C "${CMAKE_CURRENT_BINARY_DIR}/generated/sim_font_bin.c")
add_custom_command(
    OUTPUT "${SIM_FONT_BIN_C}"
    COMMAND ${CMAKE_COMMAND}
        "-DINPUT=${SIM_FONT_BIN}"
        "-DOUTPUT=${SIM_FONT_BIN_C}"
        -DSYMBOL=sim_font_bin
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/embed_bin.cmake"
    DEPENDS "${SIM_FONT_BIN}" "${CMAKE_CURRENT_LIST_DIR}/cmake/embed_bin.cmake"
    COMMENT "Embedding font bin for gui_simulator"
    VERBATIM
)

add_executable(gui_simulator
    sim_main.c
    "${SIM_FONT_BIN_C}"
    fakes/cycle_counter_sim.c
    sim_clock.c
    sim_display.c
    sim_script.c
    fakes/platform_lcd_sim.c
    fakes/platform_touch_sim.c
    fakes/platform_temp_sim.c
    fakes/freertos_sim.c
    fakes/resource_sim.c
    fakes/music_sim.c
    fakes/playback_sim.c
    fakes/log_sim.c
    fakes/music_background_sim.c
    fakes/settings_flash_sim.c
    ${SERVICE_GUI_SOURCES}
    ${RESOURCE_PACK_SOURCES}
    ${APP_GUI_MUSIC_SOURCES}
)

# shim/ 必须排在仓库根之前：Service/gui 以仓库相对路径包含 FreeRTOS 头，
# 由此解析到替身而不是 vendor 内核头。
target_include_directories(gui_simulator PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${REPO_ROOT}"
)
# 固定模拟器的 Firmware 版本字符串，避免随 git commit SHA 变化导致场景帧哈希漂移。
target_compile_definitions(gui_simulator PRIVATE
    SETTINGS_ABOUT_FW_VERSION_OVERRIDE="0.12.0"
    SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE="Sim"
)
target_compile_features(gui_simulator PRIVATE c_std_11)
target_compile_options(gui_simulator PRIVATE -Wall -Wextra)
target_link_libraries(gui_simulator PRIVATE lvgl_sim sdl2_sim)

add_custom_command(TARGET gui_simulator POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SDL2_ROOT}/bin/SDL2.dll"
        "$<TARGET_FILE_DIR:gui_simulator>"
)
