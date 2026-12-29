idf_component_register(
    SRCS "src/bt_media.c"
    INCLUDE_DIRS "include"
    REQUIRES bt_core lcd43 espressif__esp_board_manager espressif__esp_new_jpeg espressif__libpng fatfs vfs
)
