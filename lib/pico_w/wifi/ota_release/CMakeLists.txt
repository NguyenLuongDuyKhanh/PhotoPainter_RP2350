add_library(picow_ota_release INTERFACE)

target_sources(picow_ota_release INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/ota_update.c
        )

target_include_directories(picow_ota_release INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/..
        ${CMAKE_CURRENT_LIST_DIR}/../../../FatFs_SPI/sd_driver
        ${CMAKE_CURRENT_LIST_DIR}/../../../Logger
        )

target_link_libraries(picow_ota_release INTERFACE
        pico_cyw43_arch_lwip_poll
        pico_lwip_mbedtls
        pico_mbedtls
        pico_sha256
        FatFs_SPI
        Logger
        )
