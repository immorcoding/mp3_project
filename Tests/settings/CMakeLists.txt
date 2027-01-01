cmake_minimum_required(VERSION 3.22)

project(settings_host_tests LANGUAGES C)

enable_testing()

set(SETTINGS_HOST_COMMON_SOURCES
    ../../APP/apps/settings/settings_about.c
    ../../APP/apps/settings/settings_app.c
    ../../APP/apps/settings/settings_background.c
    ../../APP/apps/settings/settings_foreground.c
    ../../APP/apps/settings/settings_keys.c
    ../../APP/apps/settings/settings_persistence.c
    ../../APP/apps/settings/settings_store.c
    ../../APP/apps/settings/gui/gui_settings.c
    ../../APP/ui_cell/ui_cell.c
    ../../APP/ui_cell/ui_cell_stats.c
    ../stubs/freertos/freertos_stub.c
    ../stubs/lock_env/lock_env_cycle_counter.c
    ../stubs/lock_env/lock_env_log.c
)

function(add_settings_host_test target_name test_name test_source)
    add_executable(${target_name}
        ${test_source}
        ${SETTINGS_HOST_COMMON_SOURCES}
    )
    target_include_directories(${target_name} BEFORE PRIVATE ../stubs/freertos ../stubs/lock_env ../..)
    target_compile_definitions(${target_name} PRIVATE
        SETTINGS_ABOUT_FW_VERSION_OVERRIDE="testfw"
        SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE="Host"
    )
    target_compile_features(${target_name} PRIVATE c_std_11)
    target_compile_options(${target_name} PRIVATE -Wall -Wextra -Werror -UNDEBUG)
    add_test(NAME ${test_name} COMMAND ${target_name})
endfunction()

# 构建目标名故意取短（set_*_tests）：防 pre-push 临时目录触发 Windows MAX_PATH（260）溢出。
add_settings_host_test(set_app_tests settings_app test_settings_app.c)
add_settings_host_test(set_about_tests settings_about test_settings_about.c)
add_settings_host_test(set_pers_tests settings_persistence test_settings_persistence.c)
add_settings_host_test(set_keys_tests settings_keys_autolock test_settings_keys_autolock.c)
add_settings_host_test(set_e2e_tests settings_e2e test_settings_e2e.c)
