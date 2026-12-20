cmake_minimum_required(VERSION 3.12)
include(pico_sdk_import.cmake)
project(Pico_ePaper_73)

set(LOG_LEVEL "DEBUG" CACHE STRING "Logging level: ERROR, INFO, or DEBUG")
set_property(CACHE LOG_LEVEL PROPERTY STRINGS ERROR INFO DEBUG)
string(TOUPPER "${LOG_LEVEL}" LOG_LEVEL_UPPER)

if(LOG_LEVEL_UPPER STREQUAL "ERROR")
    set(LOG_LEVEL_VALUE 1)
elseif(LOG_LEVEL_UPPER STREQUAL "INFO")
    set(LOG_LEVEL_VALUE 2)
elseif(LOG_LEVEL_UPPER STREQUAL "DEBUG")
    set(LOG_LEVEL_VALUE 3)
else()
    message(FATAL_ERROR "Invalid LOG_LEVEL '${LOG_LEVEL}'. Choose ERROR, INFO, or DEBUG.")
endif()

add_compile_definitions(LOG_LEVEL=${LOG_LEVEL_VALUE})

pico_sdk_init()

# add a compilation subdirectory
add_subdirectory(lib/Config)
add_subdirectory(lib/e-Paper)
add_subdirectory(lib/RTC)
add_subdirectory(lib/Fonts)
add_subdirectory(lib/GUI)
add_subdirectory(lib/led)
add_subdirectory(examples)
add_subdirectory(lib/FatFs_SPI build)
add_subdirectory(lib/pico_w)
#add_subdirectory(lib/pico_w/wifi/ntp_client)
add_subdirectory(lib/lvgl)
add_subdirectory(lib/mpu6050)

# add a header directory
include_directories(examples)
include_directories(./lib/Logger)
include_directories(./lib/Config)
include_directories(./lib/GUI)
include_directories(./lib/RTC)
include_directories(./lib/led)
include_directories(./lib/pico_w/wifi)
include_directories(./lib/pico_w/wifi/ntp_client)
include_directories(./lib/lvgl)

# add_library(haw_mpu6050 STATIC src/MPU6050.c)
# target_include_directories(haw_mpu6050 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# target_link_libraries(haw_mpu6050 PUBLIC pico_stdlib hardware_i2c)

# generate an executable file
add_executable(epd
main.c
)

# enable usb output, disable uart output
# PhotoPainter_RP2350
pico_enable_stdio_usb(epd 0)
pico_enable_stdio_uart(epd 1)

# create map/bin/hex/uf2 file etc.
pico_add_extra_outputs(epd)

target_link_libraries(epd LVGL pico_low_power examples ePaper GUI led Fonts Config RTC FatFs_SPI picow_ntp_client_poll haw_mpu6050)
