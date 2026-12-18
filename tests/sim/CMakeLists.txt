# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.16)
project(mosaico_pocket_tests C)
enable_testing()

get_filename_component(PRODUCT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
option(MOSAICO_STANDALONE_SIM
    "Build host tests and simulator without mosaico-idea-sdk" OFF)

set(MOSAICO_USE_SDK OFF)
if(NOT MOSAICO_STANDALONE_SIM)
    if(NOT MOSAICO_IDEA_SDK_ROOT AND NOT "$ENV{MOSAICO_IDEA_SDK_ROOT}" STREQUAL "")
        set(MOSAICO_IDEA_SDK_ROOT "$ENV{MOSAICO_IDEA_SDK_ROOT}")
    endif()
    if(NOT MOSAICO_IDEA_SDK_ROOT)
        foreach(_sdk_cand
            "${PRODUCT_ROOT}/third_party/mosaico-idea-sdk"
            "${PRODUCT_ROOT}/../../vibe_coding/mosaico-idea-sdk"
            "${PRODUCT_ROOT}/../../../vibe_coding/mosaico-idea-sdk")
            if(EXISTS "${_sdk_cand}/tools/validate_product_manifest.py")
                get_filename_component(MOSAICO_IDEA_SDK_ROOT "${_sdk_cand}" ABSOLUTE)
                break()
            endif()
        endforeach()
    endif()
    if(MOSAICO_IDEA_SDK_ROOT AND EXISTS "${MOSAICO_IDEA_SDK_ROOT}/tools/validate_product_manifest.py")
        set(MOSAICO_USE_SDK ON)
    endif()
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
if(MOSAICO_USE_SDK)
    message(STATUS "Mosaico Pocket host build: SDK mode (${MOSAICO_IDEA_SDK_ROOT})")
    set(_MANIFEST_TOOL "${MOSAICO_IDEA_SDK_ROOT}/tools/validate_product_manifest.py")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}"
            "${_MANIFEST_TOOL}"
            "${PRODUCT_ROOT}/product.json" --require-480-profile --strict-fonts
            --emit-cmake "${CMAKE_CURRENT_BINARY_DIR}/mosaico-product-manifest.cmake"
        RESULT_VARIABLE manifest_result)
else()
    message(STATUS "Mosaico Pocket host build: standalone mode (skipping SDK-only care_automation)")
    set(_MANIFEST_TOOL "${PRODUCT_ROOT}/tools/standalone_manifest.py")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}"
            "${_MANIFEST_TOOL}"
            "${PRODUCT_ROOT}/product.json"
            --emit-cmake "${CMAKE_CURRENT_BINARY_DIR}/mosaico-product-manifest.cmake"
        RESULT_VARIABLE manifest_result)
endif()
if(NOT manifest_result EQUAL 0)
    message(FATAL_ERROR "Product manifest validation failed")
endif()
include("${CMAKE_CURRENT_BINARY_DIR}/mosaico-product-manifest.cmake")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${PRODUCT_ROOT}/product.json"
    "${MOSAICO_PRODUCT_COPY_FILE}"
    "${MOSAICO_PRODUCT_LAYOUT_FILE}"
    "${_MANIFEST_TOOL}")

include("${PRODUCT_ROOT}/tools/cmake/app_catalog.cmake")
list(APPEND MOSAICO_PRODUCT_INCLUDE_DIRS "${CMAKE_BINARY_DIR}/pocket_apps")
set(POCKET_COMMON_SRCS ${POCKET_APP_SOURCES}
    ${MOSAICO_PRODUCT_COMMON_SOURCES}
    ${MOSAICO_PRODUCT_SIMULATOR_SOURCES})
set(POCKET_FONTS_SRC "${PRODUCT_ROOT}/main/generated/mp_fonts_data.c")
set(POCKET_CODE_SRCS ${POCKET_COMMON_SRCS})
list(FILTER POCKET_CODE_SRCS EXCLUDE REGEX "mp_fonts_data\\.c$")

if(MOSAICO_USE_SDK)
    set(MOSAICO_HOST_REQUIRE_FREETYPE ON CACHE BOOL "" FORCE)
    include("${MOSAICO_IDEA_SDK_ROOT}/cmake/mosaico_host_components.cmake")
    set(POCKET_SDK_INCLUDES "")
    set(POCKET_SDK_CORE_SRCS "")
    set(POCKET_SDK_FONT_SRCS "")
    set(POCKET_SDK_HOST_LIBS mosaico::sdk_host mosaico::product_contract)
    set(POCKET_SIM_SYSTEM_FONT_PATH "${MOSAICO_HOST_SYSTEM_FONT_OTF}")
    set(POCKET_TEST_SYSTEM_FONT_PATH "${MOSAICO_HOST_SYSTEM_FONT_OTF}")
else()
    set(SHIM_ROOT "${PRODUCT_ROOT}/sim/standalone_shim")
    set(POCKET_SDK_INCLUDES "${SHIM_ROOT}/include")
    set(POCKET_QR_SRCS "${SHIM_ROOT}/src/mosaico_qr_shim.c")
    set(POCKET_QR_INCLUDE "${SHIM_ROOT}/include")
    set(POCKET_SDK_CORE_SRCS "${SHIM_ROOT}/src/mosaico_product_shim.c")
    set(POCKET_SDK_FONT_SRCS
        "${SHIM_ROOT}/src/mosaico_gfx.c"
        "${SHIM_ROOT}/src/mosaico_gfb_reader.c"
        "${SHIM_ROOT}/src/mosaico_otf_cache.c"
        "${SHIM_ROOT}/src/mosaico_canvas_font.c"
        "${SHIM_ROOT}/src/mosaico_jpeg_enc.c"
        "${SHIM_ROOT}/src/mosaico_jpeg_dec.c"
        "${SHIM_ROOT}/src/mosaico_zlib.c"
        "${SHIM_ROOT}/src/mosaico_tz.c"
        "${SHIM_ROOT}/src/mosaico_tz_net.c"
        "${SHIM_ROOT}/src/mosaico_lunar.c"
        "${SHIM_ROOT}/src/mosaico_dsp.c"
        "${SHIM_ROOT}/src/mosaico_audio.c")
    set(POCKET_SIM_SYSTEM_FONT_PATH "")
    set(POCKET_TEST_SYSTEM_FONT_PATH "")
    if(NOT "$ENV{MOSAICO_SYSTEM_FONT}" STREQUAL "" AND EXISTS "$ENV{MOSAICO_SYSTEM_FONT}")
        set(POCKET_SIM_SYSTEM_FONT_PATH "$ENV{MOSAICO_SYSTEM_FONT}")
        set(POCKET_TEST_SYSTEM_FONT_PATH "$ENV{MOSAICO_SYSTEM_FONT}")
    else()
        foreach(_font_cand
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
            "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc"
            "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc"
            "/System/Library/Fonts/Hiragino Sans GB.ttc"
            "/System/Library/Fonts/STHeiti Medium.ttc"
            "/System/Library/Fonts/Supplemental/Arial Unicode.ttf")
            if(EXISTS "${_font_cand}")
                set(POCKET_SIM_SYSTEM_FONT_PATH "${_font_cand}")
                set(POCKET_TEST_SYSTEM_FONT_PATH "${_font_cand}")
                break()
            endif()
        endforeach()
        if(NOT POCKET_SIM_SYSTEM_FONT_PATH AND EXISTS "${PRODUCT_ROOT}/device/NotoSansSC-Idea.otf")
            set(POCKET_SIM_SYSTEM_FONT_PATH "${PRODUCT_ROOT}/device/NotoSansSC-Idea.otf")
        endif()
    endif()
endif()

set(POCKET_INCLUDES
    "${MOSAICO_PRODUCT_ADAPTER_INCLUDE_DIR}"
    "${MOSAICO_PRODUCT_CONTRACT_INCLUDE_DIR}"
    ${MOSAICO_PRODUCT_INCLUDE_DIRS}
    ${POCKET_SDK_INCLUDES})

set(SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)

# Host QR encoder library in standalone mode (SDK mode uses mosaico::qr via mosaico::sdk_host)
if(NOT MOSAICO_USE_SDK)
    add_library(mosaico_qr_host STATIC ${POCKET_QR_SRCS})
    set_property(TARGET mosaico_qr_host PROPERTY C_STANDARD 11)
    set_property(TARGET mosaico_qr_host PROPERTY POSITION_INDEPENDENT_CODE ON)
    target_compile_options(mosaico_qr_host PRIVATE -Wall -Wextra -Werror)
    target_include_directories(mosaico_qr_host PUBLIC "${POCKET_QR_INCLUDE}")
    set(POCKET_SDK_HOST_LIBS mosaico_qr_host)
endif()

# Compile the generated glyph table once and share across all host targets
add_library(mp_fonts_data_host STATIC "${POCKET_FONTS_SRC}")
set_property(TARGET mp_fonts_data_host PROPERTY C_STANDARD 11)
set_property(TARGET mp_fonts_data_host PROPERTY POSITION_INDEPENDENT_CODE ON)
target_compile_options(mp_fonts_data_host PRIVATE -O2)
target_include_directories(mp_fonts_data_host PUBLIC
    "${PRODUCT_ROOT}/main/generated"
    "${PRODUCT_ROOT}/main/core"
    ${POCKET_SDK_INCLUDES})
target_link_libraries(mp_fonts_data_host PUBLIC ${POCKET_SDK_HOST_LIBS})

# Host JPEG decoding uses the zero-dependency C11 decoder in mosaico_jpeg_dec.c (no ImageIO required).
set(HOST_IMG_LIBS "")

find_package(ZLIB REQUIRED)
find_path(HOST_FREETYPE_INC ft2build.h
    HINTS /opt/homebrew/opt/freetype/include/freetype2 /usr/local/opt/freetype/include/freetype2
    PATH_SUFFIXES freetype2)
find_library(HOST_FREETYPE_LIB freetype
    HINTS /opt/homebrew/opt/freetype/lib /usr/local/opt/freetype/lib)
find_path(HOST_OPUS_INC opus/opus.h
    HINTS /opt/homebrew/opt/opus/include /usr/local/opt/opus/include)
find_library(HOST_OPUS_LIB opus
    HINTS /opt/homebrew/opt/opus/lib /usr/local/opt/opus/lib)
if(NOT HOST_FREETYPE_INC OR NOT HOST_FREETYPE_LIB)
    message(FATAL_ERROR "Host FreeType development library not found (install freetype)")
endif()
if(NOT HOST_OPUS_INC OR NOT HOST_OPUS_LIB)
    message(FATAL_ERROR "Host Opus development library not found (install opus)")
endif()
list(APPEND POCKET_INCLUDES "${HOST_FREETYPE_INC}" "${HOST_OPUS_INC}")
set(HOST_CODEC_LIBS ZLIB::ZLIB "${HOST_FREETYPE_LIB}" "${HOST_OPUS_LIB}")

# Shared ASan+UBSan core library for unit tests
add_library(pocket_test_core STATIC
    "${MOSAICO_PRODUCT_ADAPTER_SOURCE}"
    ${POCKET_CODE_SRCS}
    "${MOSAICO_PRODUCT_CONTRACT_SOURCE}"
    ${POCKET_SDK_CORE_SRCS}
    ${POCKET_SDK_FONT_SRCS})
set_property(TARGET pocket_test_core PROPERTY C_STANDARD 11)
target_compile_definitions(pocket_test_core PRIVATE
    MP_PRODUCT_ASSETS_DIR="${PRODUCT_ROOT}/assets"
    MP_FONT_USE_FREETYPE=1
    MOSAICO_OTF_CACHE_HAS_FREETYPE=1)
if(POCKET_SIM_SYSTEM_FONT_PATH)
    target_compile_definitions(pocket_test_core PRIVATE
        MP_SIM_SYSTEM_FONT_OTF="${POCKET_SIM_SYSTEM_FONT_PATH}")
endif()
target_compile_options(pocket_test_core PRIVATE -Wall -Wextra -Werror -UNDEBUG ${SAN_FLAGS})
target_include_directories(pocket_test_core PUBLIC ${POCKET_INCLUDES})
target_link_libraries(pocket_test_core PUBLIC mp_fonts_data_host ${POCKET_SDK_HOST_LIBS} ${HOST_IMG_LIBS} ${HOST_CODEC_LIBS})

add_custom_target(pocket_tests)
function(pocket_test target name)
    add_executable(${target} ${ARGN})
    add_dependencies(pocket_tests ${target})
    set_property(TARGET ${target} PROPERTY C_STANDARD 11)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -UNDEBUG ${SAN_FLAGS})
    target_link_options(${target} PRIVATE ${SAN_FLAGS})
    target_link_libraries(${target} PRIVATE pocket_test_core m)
    add_test(NAME ${name} COMMAND ${target})
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "MP_NET_OFFLINE_TEST=1;MP_BFANS_OFFLINE_TEST=1;MP_MARKET_OFFLINE_TEST=1")
endfunction()

include("${CMAKE_BINARY_DIR}/pocket_apps/tests.cmake")
pocket_test(notifications_test notifications test_notifications.c)
pocket_test(vibe_test vibe_settings test_vibe.c)
pocket_test(transfer_test media_transfer test_transfer.c)
pocket_test(camera_test camera_vision test_camera.c test_camera_session.c)
pocket_test(product_adapter_test product_adapter test_product_adapter.c)
pocket_test(mosaico_pocket_test mosaico_pocket test_mosaico_pocket.c)
if(POCKET_TEST_SYSTEM_FONT_PATH AND EXISTS "${POCKET_TEST_SYSTEM_FONT_PATH}")
    target_compile_definitions(mosaico_pocket_test PRIVATE
        MP_TEST_SYSTEM_FONT_OTF="${POCKET_TEST_SYSTEM_FONT_PATH}")
endif()
pocket_test(aquarium_test aquarium_motion test_aquarium.c)
pocket_test(garden_test garden_growth test_garden.c)
pocket_test(bfans_test bilibili_accounts test_bfans.c)
pocket_test(tz_test timezone test_tz.c)
pocket_test(live_feeds_test live_feeds test_live_feeds.c)

# Shared -O2 -fPIC core library reused by both headless renderer and web simulator
set(SIM_CORE_SRCS ${POCKET_CODE_SRCS} "${MOSAICO_PRODUCT_CONTRACT_SOURCE}")
list(FILTER SIM_CORE_SRCS EXCLUDE REGEX "product_board_config\\.c$")
add_library(pocket_sim_core STATIC ${SIM_CORE_SRCS} ${POCKET_SDK_FONT_SRCS} "${PRODUCT_ROOT}/sim/mp_review.c")
target_include_directories(pocket_sim_core PRIVATE "${PRODUCT_ROOT}/sim")
target_compile_definitions(pocket_sim_core PRIVATE MP_UI_INSPECT=1)
set_property(TARGET pocket_sim_core PROPERTY C_STANDARD 11)
set_property(TARGET pocket_sim_core PROPERTY POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(pocket_sim_core PRIVATE
    MP_PRODUCT_ASSETS_DIR="${PRODUCT_ROOT}/assets"
    MP_BFANS_CACHE_DIR="${CMAKE_CURRENT_BINARY_DIR}"
    MP_FONT_USE_FREETYPE=1
    MOSAICO_OTF_CACHE_HAS_FREETYPE=1
    MP_SIM_SYSTEM_FONT="${POCKET_SIM_SYSTEM_FONT_PATH}"
    MP_SIM_SYSTEM_FONT_OTF="${POCKET_SIM_SYSTEM_FONT_PATH}"
    MP_SIM_SYSTEM_FONT_FALLBACK="${PRODUCT_ROOT}/build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts_fallback.gspb")
target_compile_options(pocket_sim_core PRIVATE -Wall -Wextra -Werror -O2)
target_include_directories(pocket_sim_core PUBLIC ${POCKET_INCLUDES})
target_link_libraries(pocket_sim_core PUBLIC mp_fonts_data_host ${POCKET_SDK_HOST_LIBS} ${HOST_IMG_LIBS} ${HOST_CODEC_LIBS})

# 3. Headless 480x480 Visual Verification Renderer
add_executable(mp_sim_headless "${PRODUCT_ROOT}/sim/mp_sim_headless.c")
set_property(TARGET mp_sim_headless PROPERTY C_STANDARD 11)
target_compile_options(mp_sim_headless PRIVATE -Wall -Wextra -Werror -O2)
target_link_libraries(mp_sim_headless PRIVATE pocket_sim_core m)

# 4. Shared Library for Interactive Browser Simulator (sim/web_server.py)
add_library(mp_pocket_sim SHARED "${PRODUCT_ROOT}/sim/mp_sim_lib.c")
set_property(TARGET mp_pocket_sim PROPERTY C_STANDARD 11)
target_compile_options(mp_pocket_sim PRIVATE -Wall -Wextra -Werror -O2)
target_link_libraries(mp_pocket_sim PRIVATE pocket_sim_core m)

# Always verify the standalone ABI v3 + ISO/IEC 18004 QR host shim in both modes.
add_executable(standalone_shim_test
    test_standalone_shim.c
    "${PRODUCT_ROOT}/sim/standalone_shim/src/mosaico_product_shim.c"
    "${PRODUCT_ROOT}/sim/standalone_shim/src/mosaico_qr_shim.c")
add_dependencies(pocket_tests standalone_shim_test)
set_property(TARGET standalone_shim_test PROPERTY C_STANDARD 11)
target_include_directories(standalone_shim_test PRIVATE "${PRODUCT_ROOT}/sim/standalone_shim/include")
target_compile_options(standalone_shim_test PRIVATE -Wall -Wextra -Werror -UNDEBUG ${SAN_FLAGS})
target_link_options(standalone_shim_test PRIVATE ${SAN_FLAGS})
add_test(NAME standalone_shim COMMAND standalone_shim_test)

# Run Pocket events through the SDK's real local rule interpreter.
if(MOSAICO_USE_SDK)
    set(BOARD_ROOT "${MOSAICO_IDEA_SDK_ROOT}/components/mosaico_board")
    if(EXISTS "${BOARD_ROOT}/src/board_rules.c")
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/care_config/sdkconfig.h" "#pragma once\n#define CONFIG_MOSAICO_AUTOMATIONS 1\n")
        pocket_test(care_test care_automation test_care.c "${BOARD_ROOT}/src/board_rules.c"
            "${PRODUCT_ROOT}/main/core/mp_care_rules.c"
            "${PRODUCT_ROOT}/main/core/mp_bg.c"
            "${PRODUCT_ROOT}/main/apps/desk/app_aquarium.c"
            "${PRODUCT_ROOT}/main/apps/desk/app_plant.c")
        target_include_directories(care_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/care_config" "${BOARD_ROOT}/private")
        target_compile_definitions(care_test PRIVATE CONFIG_MOSAICO_AUTOMATIONS=1)
    endif()
endif()
