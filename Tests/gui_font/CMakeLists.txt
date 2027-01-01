cmake_minimum_required(VERSION 3.22)

project(gui_font_host_tests LANGUAGES C)

enable_testing()

# 共用生产 LVGL 的字形查找和模拟器配置；无需初始化 GUI、FreeRTOS 或 HAL。
set(LVGL_ROOT ../../Middlewares/Third_Party/LVGL)
add_library(gui_font_lvgl STATIC
    ${LVGL_ROOT}/src/font/lv_font.c
    ${LVGL_ROOT}/src/font/lv_font_fmt_txt.c
    ${LVGL_ROOT}/src/misc/lv_utils.c
)
target_compile_definitions(gui_font_lvgl PUBLIC LV_CONF_PATH=sim_lv_conf.h)
target_include_directories(gui_font_lvgl PUBLIC
    ${LVGL_ROOT}
    ../../Tools/gui_simulator/config
    ../..
)

set(GUI_FONT_COMMON_SOURCES
    gui_font_test_support.c
    ../../Service/gui/font/gui_service_font_decoder.c
    ../../Components/resource_pack/resource_pack.c
    ../../Components/resource_pack/resource_pack_binary.c
    ../../Components/resource_pack/resource_pack_font.c
    ../../Components/resource_pack/resource_pack_image.c
)

add_executable(gui_font_decode_synthetic_tests
    test_gui_font_decode_synthetic.c
    ${GUI_FONT_COMMON_SOURCES}
)

add_executable(gui_font_decode_committed_tests
    test_gui_font_decode_committed.c
    ${GUI_FONT_COMMON_SOURCES}
)
target_compile_definitions(gui_font_decode_committed_tests PRIVATE
    TEST_FONT_BIN_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../../Resources/fonts/noto_sans_cjk_sc_12_4bpp.bin"
    TEST_READING_FONT_BIN_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../../Resources/fonts/noto_sans_cjk_sc_20_4bpp.bin"
)

add_executable(gui_font_runtime_tests
    test_gui_font_runtime.c
    ${GUI_FONT_COMMON_SOURCES}
    ../../Service/resource/resource_service.c
    ../../Service/gui/font/gui_service_font.c
    ${LVGL_ROOT}/src/font/lv_font_montserrat_12.c
    ${LVGL_ROOT}/src/misc/lv_printf.c
)

foreach(target gui_font_decode_synthetic_tests gui_font_decode_committed_tests gui_font_runtime_tests)
    target_link_libraries(${target} PRIVATE gui_font_lvgl)
    target_compile_features(${target} PRIVATE c_std_11)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -UNDEBUG)
endforeach()

add_test(NAME gui_font_decode_synthetic COMMAND gui_font_decode_synthetic_tests)
add_test(NAME gui_font_decode_committed COMMAND gui_font_decode_committed_tests)

# FULL 自带 Python，便于用真实打包器验整条链；仅安装主机 C 工具时仍可运行上面两项。
find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME gui_font_runtime
        COMMAND "${Python3_EXECUTABLE}" -I -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/test_font_runtime.py"
                "$<TARGET_FILE:gui_font_runtime_tests>"
    )
    add_test(NAME gui_font_reading_sample_pack
        COMMAND "${Python3_EXECUTABLE}" -I -X utf8 "${CMAKE_CURRENT_SOURCE_DIR}/test_reading_font_sample_pack.py"
                "$<TARGET_FILE:gui_font_decode_committed_tests>"
    )
endif()
