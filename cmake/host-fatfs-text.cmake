# 主机测试和模拟器链接生产 CP936 查表，配置只去掉目标板头文件。
set(FATFS_TEXT_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
set(FATFS_TEXT_CONFIG "${FATFS_TEXT_ROOT}/FATFS/Target/ffconf.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FATFS_TEXT_CONFIG}")
file(READ "${FATFS_TEXT_CONFIG}" HOST_FFCONF)
foreach(HEADER main.h stm32h7xx_hal.h bsp_driver_sd.h)
    string(REPLACE "#include \"${HEADER}\"" "" HOST_FFCONF "${HOST_FFCONF}")
endforeach()
file(CONFIGURE OUTPUT host_fatfs_text/ffconf.h CONTENT "${HOST_FFCONF}" @ONLY)

add_library(host_fatfs_text STATIC
    "${FATFS_TEXT_ROOT}/Service/filesystem/filesystem_text.c"
    "${FATFS_TEXT_ROOT}/Middlewares/Third_Party/FatFs/src/option/cc936.c")
target_include_directories(host_fatfs_text PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/host_fatfs_text" "${FATFS_TEXT_ROOT}")
