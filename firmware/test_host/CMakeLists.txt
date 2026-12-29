cmake_minimum_required(VERSION 3.16)
project(bt_host_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wextra -Wno-unused-parameter -O2")

get_filename_component(FW_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# Locate cJSON (can pass -DCJSON_DIR=... or fallback to IDF bundled cJSON)
if(NOT DEFINED CJSON_DIR)
    if(EXISTS "$ENV{HOME}/esp/esp-idf-v6.1.1/components/json/cJSON")
        set(CJSON_DIR "$ENV{HOME}/esp/esp-idf-v6.1.1/components/json/cJSON")
    elseif(EXISTS "${FW_DIR}/test_host/deps/cJSON")
        set(CJSON_DIR "${FW_DIR}/test_host/deps/cJSON")
    endif()
endif()

find_library(M_LIB m)
find_package(Threads REQUIRED)
find_package(PNG QUIET)

# Pure C firmware components
file(GLOB BT_CORE_SRCS "${FW_DIR}/components/bt_core/src/*.c")
add_library(bt_core_host STATIC ${BT_CORE_SRCS})
target_include_directories(bt_core_host PUBLIC "${FW_DIR}/components/bt_core/include")
target_link_libraries(bt_core_host PUBLIC Threads::Threads ${M_LIB})

add_library(bt_audio_host STATIC "${FW_DIR}/components/bt_audio/src/bt_synth.c" "${FW_DIR}/components/bt_audio/src/bt_audio.c")
target_include_directories(bt_audio_host PUBLIC "${FW_DIR}/components/bt_audio/include")
target_link_libraries(bt_audio_host PUBLIC bt_core_host ${M_LIB})

add_library(cjson_host STATIC "${CJSON_DIR}/cJSON.c")
target_include_directories(cjson_host PUBLIC "${CJSON_DIR}")

add_library(bt_net_host STATIC
    "${FW_DIR}/components/bt_net/src/bt_parsers.c"
    "${FW_DIR}/components/bt_net/src/bt_wifi.c"
    "${FW_DIR}/components/bt_net/src/bt_api.c"
    "${FW_DIR}/components/bt_net/src/bt_net_service.c"
)
target_include_directories(bt_net_host PUBLIC "${FW_DIR}/components/bt_net/include")
target_link_libraries(bt_net_host PUBLIC bt_core_host bt_audio_host cjson_host ${M_LIB})

add_library(bt_webui_host STATIC "${FW_DIR}/components/bt_webui/src/bt_webui_api.c")
target_include_directories(bt_webui_host PUBLIC "${FW_DIR}/components/bt_webui/include")
target_link_libraries(bt_webui_host PUBLIC bt_core_host cjson_host)

add_library(bt_camera_host STATIC
    "${FW_DIR}/components/bt_camera/src/bt_camera.c"
    "${FW_DIR}/components/bt_camera/quirc/quirc.c"
    "${FW_DIR}/components/bt_camera/quirc/decode.c"
    "${FW_DIR}/components/bt_camera/quirc/identify.c"
    "${FW_DIR}/components/bt_camera/quirc/version_db.c"
)
target_include_directories(bt_camera_host PUBLIC
    "${FW_DIR}/components/bt_camera/include"
    "${FW_DIR}/components/bt_camera/quirc"
)
target_link_libraries(bt_camera_host PUBLIC bt_core_host)

add_library(bt_media_host STATIC "${FW_DIR}/components/bt_media/src/bt_media.c")
target_include_directories(bt_media_host PUBLIC "${FW_DIR}/components/bt_media/include")
target_link_libraries(bt_media_host PUBLIC bt_core_host)
if(PNG_FOUND)
    target_compile_definitions(bt_media_host PRIVATE BT_HAVE_LIBPNG=1)
    target_link_libraries(bt_media_host PUBLIC PNG::PNG)
endif()

# Unit test runner
add_executable(test_unit test_unit.c)
target_link_libraries(test_unit PRIVATE bt_core_host bt_audio_host bt_net_host bt_webui_host bt_camera_host bt_media_host cjson_host ${M_LIB})

# Chart/price performance benchmark (BASELINE v1.3.0 vs OPTIMIZED v1.4.0)
add_executable(bench_chart bench_chart.c)
target_link_libraries(bench_chart PRIVATE bt_core_host bt_net_host cjson_host ${M_LIB})

# Optional headless LVGL 9.5 screenshot renderer
if(DEFINED LVGL_DIR AND EXISTS "${LVGL_DIR}/lvgl.h")
    find_package(PNG REQUIRED)
    add_compile_definitions(LV_CONF_INCLUDE_SIMPLE LV_CONF_PATH="${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h")
    include_directories("${CMAKE_CURRENT_SOURCE_DIR}" "${LVGL_DIR}")

    file(GLOB_RECURSE LVGL_SRCS "${LVGL_DIR}/src/*.c")
    add_library(lvgl_host STATIC ${LVGL_SRCS})
    target_include_directories(lvgl_host PUBLIC "${LVGL_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")

    file(GLOB BT_UI_SRCS "${FW_DIR}/components/bt_ui/src/*.c")
    add_executable(render_screens render_screens.c ${BT_UI_SRCS})
    target_include_directories(render_screens PRIVATE "${FW_DIR}/components/bt_ui/include")
    target_link_libraries(render_screens PRIVATE lvgl_host bt_core_host bt_audio_host bt_net_host bt_camera_host bt_media_host PNG::PNG ${M_LIB})
endif()
