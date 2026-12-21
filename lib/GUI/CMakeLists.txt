# Find all source files in a single current directory
# Save the name to DIR_GUI_SRCS
aux_source_directory(. DIR_GUI_SRCS)

include_directories(../Config)
include_directories(../Logger)

# Generate the link library
add_library(GUI ${DIR_GUI_SRCS})
target_include_directories(GUI PRIVATE "${lvgl_SOURCE_DIR}/src/extra/libs/qrcode")
target_link_libraries(GUI PUBLIC Config LVGL)