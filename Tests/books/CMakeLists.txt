cmake_minimum_required(VERSION 3.22)
project(books_host_tests LANGUAGES C)
enable_testing()

add_executable(books_tests
    test_books.c
    ../../APP/apps/books/books_resume.c
    ../../APP/apps/books/gui/gui_resume.c
    ../stubs/books_flash/books_flash.c
    ../../APP/apps/books/gui/gui_books.c
    ../../APP/apps/books/gui/gui_reader.c
    ../../APP/apps/books/books_page.c
    ../../APP/apps/books/books_text.c
    ../../APP/apps/books/books_app.c
    ../../APP/apps/books/books_background.c
    ../../APP/apps/books/books_foreground.c
    ../../APP/ui_cell/ui_cell.c
    ../../APP/ui_cell/ui_cell_stats.c
    ../stubs/freertos/freertos_stub.c
    ../stubs/lock_env/lock_env_cycle_counter.c
    ../stubs/lock_env/lock_env_log.c)
target_include_directories(books_tests BEFORE PRIVATE ../stubs/freertos ../stubs/lock_env ../..)
target_compile_features(books_tests PRIVATE c_std_11)
target_compile_options(books_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME bookshelf COMMAND books_tests)
