add_library(picow_ap_scan INTERFACE)

target_sources(picow_ap_scan INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/wifi_ap_scan.c
        ${CMAKE_CURRENT_LIST_DIR}/../access_point/dhcpserver/dhcpserver.c
        ${CMAKE_CURRENT_LIST_DIR}/../access_point/dnsserver/dnsserver.c
        )

target_include_directories(picow_ap_scan INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/..
        ${CMAKE_CURRENT_LIST_DIR}/../access_point
        ${CMAKE_CURRENT_LIST_DIR}/../access_point/dhcpserver
        ${CMAKE_CURRENT_LIST_DIR}/../access_point/dnsserver
        ${PICO_LWIP_CONTRIB_PATH}/apps/httpd
        ${CMAKE_CURRENT_LIST_DIR}/../../../Logger
        )

target_link_libraries(picow_ap_scan INTERFACE
        pico_cyw43_arch_lwip_poll
        pico_stdlib
        pico_lwip_http
        pico_lwip_mdns
        ap_scan_content
        )

pico_add_library(ap_scan_content NOFLAG)
pico_set_lwip_httpd_content(ap_scan_content INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/content/index.shtml
        ${CMAKE_CURRENT_LIST_DIR}/content/wifi.shtml
        ${CMAKE_CURRENT_LIST_DIR}/content/images.shtml
        ${CMAKE_CURRENT_LIST_DIR}/content/upload.shtml
        ${CMAKE_CURRENT_LIST_DIR}/content/assets/web.css
        ${CMAKE_CURRENT_LIST_DIR}/content/assets/image_converter.js
        ${CMAKE_CURRENT_LIST_DIR}/content/assets/app.js
        ${CMAKE_CURRENT_LIST_DIR}/content/404.html
        ${CMAKE_CURRENT_LIST_DIR}/content/404.response
        )
