cmake_minimum_required(VERSION 3.12)
include(pico_sdk_import.cmake)
project(Pico_ePaper_73)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/firmware.json")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/firmware.json" FIRMWARE_JSON)
string(JSON FIRMWARE_VERSION GET "${FIRMWARE_JSON}" "version")
if(NOT FIRMWARE_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "Invalid firmware version '${FIRMWARE_VERSION}' in firmware.json")
endif()
add_compile_definitions(FIRMWARE_VERSION="${FIRMWARE_VERSION}")

include(FetchContent)
if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(nlohmann_json)
if(NOT nlohmann_json_POPULATED)
    FetchContent_Populate(nlohmann_json)
endif()
if(NOT EXISTS "${nlohmann_json_SOURCE_DIR}/single_include/nlohmann/json.hpp")
    message(FATAL_ERROR "nlohmann/json was fetched but json.hpp is missing")
endif()

FetchContent_Declare(
    lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG v8.1.0
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(lvgl)
if(NOT lvgl_POPULATED)
    FetchContent_Populate(lvgl)
endif()
if(NOT EXISTS "${lvgl_SOURCE_DIR}/src/lvgl.h")
    message(FATAL_ERROR "LVGL was fetched but src/lvgl.h is missing")
endif()

add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json SYSTEM INTERFACE
    "${nlohmann_json_SOURCE_DIR}/single_include")

file(GLOB_RECURSE LVGL_SOURCES "${lvgl_SOURCE_DIR}/src/*.c")
add_library(LVGL ${LVGL_SOURCES})
target_compile_definitions(LVGL PUBLIC LV_CONF_SKIP LV_FONT_MONTSERRAT_48=1)
target_include_directories(LVGL PUBLIC
    "${lvgl_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/examples/inc"
)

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

set(PICO_MBEDTLS_CONFIG_FILE
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/pico_w/wifi/ota_release/mbedtls_config.h")
pico_sdk_init()

# add a compilation subdirectory
add_subdirectory(lib/Config)
add_subdirectory(lib/e-Paper)
add_subdirectory(lib/RTC)
add_library(Logger lib/Logger/log.c)
target_include_directories(Logger PUBLIC lib/Logger lib)
target_link_libraries(Logger PUBLIC FatFs_SPI)
add_subdirectory(lib/Fonts)
add_subdirectory(lib/GUI)
add_subdirectory(lib/led)
add_subdirectory(examples)
add_subdirectory(lib/FatFs_SPI build)
add_subdirectory(lib/pico_w)
#add_subdirectory(lib/pico_w/wifi/ntp_client)
add_subdirectory(lib/mpu6050 EXCLUDE_FROM_ALL)

# add a header directory
include_directories(examples)
include_directories(./lib/Logger)
include_directories(./lib/Config)
include_directories(./lib/GUI)
include_directories(./lib/RTC)
include_directories(./lib/led)
include_directories(./lib/pico_w/wifi)
include_directories(./lib/pico_w/wifi/ntp_client)

# add_library(haw_mpu6050 STATIC src/MPU6050.c)
# target_include_directories(haw_mpu6050 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# target_link_libraries(haw_mpu6050 PUBLIC pico_stdlib hardware_i2c)

# generate an executable file
add_executable(epd
main.c
lib/json_sample.cpp
)
target_include_directories(epd PRIVATE lib)
target_include_directories(epd BEFORE PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/pico_w/wifi/ota_release")
target_compile_definitions(epd PRIVATE LWIP_MDNS_RESPONDER=1 MDNS_MAX_SERVICES=1 LWIP_IGMP=1 LWIP_NUM_NETIF_CLIENT_DATA=1)
target_compile_definitions(epd PRIVATE
    PICO_CRT0_IMAGE_TYPE_TBYB=1
    ALTCP_MBEDTLS_AUTHMODE=MBEDTLS_SSL_VERIFY_REQUIRED
)
set_source_files_properties(lib/json_sample.cpp PROPERTIES
    COMPILE_DEFINITIONS JSON_NOEXCEPTION)

# enable usb output, disable uart output
# PhotoPainter_RP2350
pico_enable_stdio_usb(epd 0)
pico_enable_stdio_uart(epd 1)

# create map/bin/hex/uf2 file etc.
pico_add_extra_outputs(epd)

if(NOT TARGET picotool)
    message(FATAL_ERROR "The Pico SDK did not provide picotool")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(OTA_RELEASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/release")
set(OTA_RELEASE_FILES
    "${OTA_RELEASE_DIR}/epd.uf2"
    "${OTA_RELEASE_DIR}/ota-manifest.json"
    "${OTA_RELEASE_DIR}/ota-partition-table.uf2"
)
set(OTA_PARTITION_TABLE
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/pico_w/wifi/ota_release/partition_table.json")
set(OTA_RELEASE_SCRIPT
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/create_ota_release.py")

add_custom_command(
    OUTPUT ${OTA_RELEASE_FILES}
    COMMAND "${Python3_EXECUTABLE}" "${OTA_RELEASE_SCRIPT}"
        --firmware "${CMAKE_CURRENT_BINARY_DIR}/epd.uf2"
        --firmware-metadata "${CMAKE_CURRENT_SOURCE_DIR}/firmware.json"
        --partition-table "${OTA_PARTITION_TABLE}"
        --picotool "$<TARGET_FILE:picotool>"
        --output-dir "${OTA_RELEASE_DIR}"
    DEPENDS
        epd
        "${CMAKE_CURRENT_BINARY_DIR}/epd.uf2"
        "${CMAKE_CURRENT_SOURCE_DIR}/firmware.json"
        "${OTA_PARTITION_TABLE}"
        "${OTA_RELEASE_SCRIPT}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "Generating OTA release files"
    VERBATIM
)
add_custom_target(ota_release_assets ALL DEPENDS ${OTA_RELEASE_FILES})

target_link_libraries(
    epd 
    LVGL 
    pico_low_power 
    examples 
    ePaper 
    GUI 
    led 
    Fonts 
    Config 
    RTC 
    Logger
    FatFs_SPI 
    picow_ap_scan
    picow_ota_release
    picow_ntp_client_poll 
    haw_mpu6050 
    nlohmann_json
)
