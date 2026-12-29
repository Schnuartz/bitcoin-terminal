idf_component_register(
    SRCS "src/bt_camera.c"
         "quirc/quirc.c"
         "quirc/decode.c"
         "quirc/identify.c"
         "quirc/version_db.c"
    INCLUDE_DIRS "include" "quirc"
    REQUIRES bt_core driver espressif__esp_video
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-function -Wno-unused-variable -Wno-maybe-uninitialized)
