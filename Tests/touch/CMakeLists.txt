cmake_minimum_required(VERSION 3.22)

project(touch_host_tests LANGUAGES C)

enable_testing()

add_executable(touch_fault_tests
    test_touch_fault.c
    ../../Platform/touch/platform_touch_fault.c
)

target_include_directories(touch_fault_tests PRIVATE ../..)
target_compile_features(touch_fault_tests PRIVATE c_std_11)
target_compile_options(touch_fault_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)

add_test(NAME touch_fault_counting_and_disable COMMAND touch_fault_tests)

add_executable(ft6x36_clear_read_error_tests
    test_ft6x36_clear_read_error.c
    ../../Components/ft6x36/ft6x36.c
)

target_include_directories(ft6x36_clear_read_error_tests PRIVATE ../..)
target_compile_features(ft6x36_clear_read_error_tests PRIVATE c_std_11)
target_compile_options(ft6x36_clear_read_error_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)

add_test(NAME ft6x36_clear_read_error COMMAND ft6x36_clear_read_error_tests)
