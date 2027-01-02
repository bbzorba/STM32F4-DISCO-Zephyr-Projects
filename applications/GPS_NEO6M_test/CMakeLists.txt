cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "" FORCE)
project(gps_neo6m_test)

set(COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../sensor_test_common)
target_sources(app PRIVATE src/main.c src/gps_parse.c ${COMMON}/ap_boot.c ${COMMON}/usb_console.c)
target_include_directories(app PRIVATE ${COMMON})

# gps_test.apj: the file for the ArduPilot bootloader
add_custom_target(apj ALL
  COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/make_apj.py
          ${CMAKE_BINARY_DIR}/zephyr/zephyr.bin ${CMAKE_BINARY_DIR}/gps_test.apj "GPS NEO-6M test")
add_dependencies(apj zephyr_final)
