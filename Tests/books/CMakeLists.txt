cmake_minimum_required(VERSION 3.22)
project(books_host_tests LANGUAGES C)
enable_testing()
include(../../cmake/host-fatfs-text.cmake)

add_executable(books_tests
    test_books.c
    ../../APP/apps/books/books_resume.c
    ../../APP/apps/books/gui/gui_resume.c
    ../stubs/books_flash/books_flash.c
    ../../APP/apps/books/gui/gui_books.c
    ../../APP/apps/books/gui/gui_reader.c
    ../../APP/apps/books/books_chapters.c
    ../../APP/apps/books/books_page.c
    ../../APP/apps/books/books_text.c
    ../../APP/apps/books/books_index.c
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
target_link_libraries(books_tests PRIVATE host_fatfs_text)
add_test(NAME bookshelf COMMAND books_tests)

add_executable(chapter_tests
    test_chapters.c
    ../../APP/apps/books/books_chapters.c
    ../../APP/apps/books/books_text.c)
target_include_directories(chapter_tests PRIVATE ../..)
target_compile_features(chapter_tests PRIVATE c_std_11)
target_compile_options(chapter_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_libraries(chapter_tests PRIVATE host_fatfs_text)
add_test(NAME chapters COMMAND chapter_tests)

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
add_test(NAME long_book COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/long_book.py" "$<TARGET_FILE:books_tests>")
