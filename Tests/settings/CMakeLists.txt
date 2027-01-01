cmake_minimum_required(VERSION 3.22)

project(settings_host_tests LANGUAGES C)

enable_testing()

# 构建目标名故意取短（set_app_tests）：防 pre-push 临时目录触发 Windows MAX_PATH（260）溢出。
add_executable(set_app_tests
    test_settings_app.c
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

target_include_directories(set_app_tests BEFORE PRIVATE ../stubs/freertos ../stubs/lock_env ../..)
target_compile_definitions(set_app_tests PRIVATE
    SETTINGS_ABOUT_FW_VERSION_OVERRIDE="testfw"
    SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE="Host"
)
target_compile_features(set_app_tests PRIVATE c_std_11)
target_compile_options(set_app_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)

add_test(NAME settings_app COMMAND set_app_tests)

# 短目标名 set_about_tests：覆盖 About 5 行纯格式化、卷变化映射与前台低频结温采样。
add_executable(set_about_tests
    test_settings_about.c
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

target_include_directories(set_about_tests BEFORE PRIVATE ../stubs/freertos ../stubs/lock_env ../..)
target_compile_definitions(set_about_tests PRIVATE
    SETTINGS_ABOUT_FW_VERSION_OVERRIDE="testfw"
    SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE="Host"
)
target_compile_features(set_about_tests PRIVATE c_std_11)
target_compile_options(set_about_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)

add_test(NAME settings_about COMMAND set_about_tests)

# 持久化测试目标同样取短名（set_pers_tests），防 Windows MAX_PATH 溢出。
add_executable(set_pers_tests
    test_settings_persistence.c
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

target_include_directories(set_pers_tests BEFORE PRIVATE ../stubs/freertos ../stubs/lock_env ../..)
target_compile_definitions(set_pers_tests PRIVATE
    SETTINGS_ABOUT_FW_VERSION_OVERRIDE="testfw"
    SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE="Host"
)
target_compile_features(set_pers_tests PRIVATE c_std_11)
target_compile_options(set_pers_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)

add_test(NAME settings_persistence COMMAND set_pers_tests)

# 自动锁屏与三键绑定/盲操分发测试目标取短名（set_keys_tests），防 Windows MAX_PATH 溢出。
add_executable(set_keys_tests
    test_settings_keys_autolock.c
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

target_include_directories(set_keys_tests BEFORE PRIVATE ../stubs/freertos ../stubs/lock_env ../..)
target_compile_definitions(set_keys_tests PRIVATE
    SETTINGS_ABOUT_FW_VERSION_OVERRIDE="testfw"
    SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE="Host"
)
target_compile_features(set_keys_tests PRIVATE c_std_11)
target_compile_options(set_keys_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)

add_test(NAME settings_keys_autolock COMMAND set_keys_tests)

# 端到端全链路联测目标取短名（set_e2e_tests），防 Windows MAX_PATH 溢出。
add_executable(set_e2e_tests
    test_settings_e2e.c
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

target_include_directories(set_e2e_tests BEFORE PRIVATE ../stubs/freertos ../stubs/lock_env ../..)
target_compile_definitions(set_e2e_tests PRIVATE
    SETTINGS_ABOUT_FW_VERSION_OVERRIDE="testfw"
    SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE="Host"
)
target_compile_features(set_e2e_tests PRIVATE c_std_11)
target_compile_options(set_e2e_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)

add_test(NAME settings_e2e COMMAND set_e2e_tests)
