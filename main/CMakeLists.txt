# SPDX-License-Identifier: Apache-2.0
# ESP-IDF executes component CMake files once in an isolated dependency-scan
# process. Top-level variables are not inherited there, but BUILD_DIR is. Load
# the validated manifest output explicitly so both CMake passes select exactly
# the same source and entry point.
if(DEFINED BUILD_DIR)
    set(_mosaico_product_manifest_cmake
        "${BUILD_DIR}/mosaico-product-manifest.cmake")
else()
    set(_mosaico_product_manifest_cmake
        "${CMAKE_BINARY_DIR}/mosaico-product-manifest.cmake")
endif()
if(NOT EXISTS "${_mosaico_product_manifest_cmake}")
    message(FATAL_ERROR
        "Missing validated product manifest output: ${_mosaico_product_manifest_cmake}")
endif()
include("${_mosaico_product_manifest_cmake}")
get_filename_component(_pocket_build "${_mosaico_product_manifest_cmake}" DIRECTORY)
include("${_pocket_build}/pocket_apps/sources.cmake")
list(APPEND MOSAICO_PRODUCT_COMMON_SOURCES ${POCKET_APP_SOURCES})
list(APPEND MOSAICO_PRODUCT_INCLUDE_DIRS "${_pocket_build}/pocket_apps")

foreach(_required_product_value IN ITEMS
        MOSAICO_PRODUCT_ADAPTER_SOURCE
        MOSAICO_PRODUCT_ADAPTER_INCLUDE_DIR
        MOSAICO_PRODUCT_DESCRIPTOR_GETTER
        MOSAICO_PRODUCT_CONTRACT_SOURCE
        MOSAICO_PRODUCT_CONTRACT_INCLUDE_DIR)
    if(NOT DEFINED ${_required_product_value} OR
       "${${_required_product_value}}" STREQUAL "")
        message(FATAL_ERROR
            "Missing ${_required_product_value}; configure through product.json")
    endif()
endforeach()
foreach(_required_product_list IN ITEMS
        MOSAICO_PRODUCT_COMMON_SOURCES
        MOSAICO_PRODUCT_FIRMWARE_SOURCES
        MOSAICO_PRODUCT_INCLUDE_DIRS
        MOSAICO_PRODUCT_PRIVATE_REQUIRES
        MOSAICO_PRODUCT_ASSET_COUNT)
    if(NOT DEFINED ${_required_product_list})
        message(FATAL_ERROR
            "Missing ${_required_product_list}; configure through product.json")
    endif()
endforeach()

set(_mosaico_product_private_requires ${MOSAICO_PRODUCT_PRIVATE_REQUIRES})
if(MOSAICO_PRODUCT_ASSET_COUNT GREATER 0)
    list(APPEND _mosaico_product_private_requires espressif__esp_mmap_assets)
endif()

idf_component_register(
    SRCS
        "main.c"
        "${MOSAICO_PRODUCT_ADAPTER_SOURCE}"
        "${MOSAICO_PRODUCT_CONTRACT_SOURCE}"
        ${MOSAICO_PRODUCT_COMMON_SOURCES}
        ${MOSAICO_PRODUCT_FIRMWARE_SOURCES}
    INCLUDE_DIRS
        "."
        "${MOSAICO_PRODUCT_ADAPTER_INCLUDE_DIR}"
        "${MOSAICO_PRODUCT_CONTRACT_INCLUDE_DIR}"
        ${MOSAICO_PRODUCT_INCLUDE_DIRS}
    PRIV_REQUIRES
        mosaico_board
        mosaico_gfx
        mosaico_fonts
        mosaico_canvas_font
        mosaico_jpeg
        mosaico_zlib
        mosaico_tz
        mosaico_calendar
        mosaico_dsp
        mosaico_audio
        mosaico_nand_storage
        mosaico_iris
        esp_iris
        esp_mosaico_boot
        esp_app_format
        esp_hw_support
        espressif__tinyusb
        espressif__esp_tinyusb
        espressif__freetype
        esp_audio_codec
        nvs_flash
        ${_mosaico_product_private_requires})

# Compress embedded HTML portals (gzip) and signed iOS Shortcut archive (zlib-9)
# at build time via the shared SDK web-asset helper.
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    include("${MOSAICO_IDEA_SDK_ROOT}/cmake/mosaico_web_assets.cmake")
    mosaico_embed_compressed_assets(${COMPONENT_LIB}
        TARGET_NAME pocket_web_assets
        GZIP
            "hw/pocket_share.html:pocket_share_html_gz"
            "hw/badge_portal.html:badge_portal_html_gz"
            "hw/undercover_portal.html:undercover_portal_html_gz"
        ZLIB_HDR
            "../tools/pocket_link/shortcuts/发到 Pocket.shortcut:pocket_shortcut_z"
    )
endif()

# Bound the physical output only. Vibe keeps the user's normal brightness.
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=mosaico_hw_set_backlight")
# Observe only the voice downlink, never the microphone or product audio.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/apps/desk/supercar/speech.c")
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=play_pcm")
    if(CONFIG_MOSAICO_WAKE_PASSIVE_FOLLOWUP_ENABLE)
        # Only adjust short replies while the foreground robot is conversing.
        idf_component_get_property(_orbit_wake mosaico_wake COMPONENT_DIR)
        set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/apps/desk/supercar/speech.c"
                     APPEND PROPERTY INCLUDE_DIRECTORIES "${_orbit_wake}/private")
        target_link_options(${COMPONENT_LIB} INTERFACE
            "-Wl,--wrap=mosaico_wake_followup_gate_arm"
            "-Wl,--wrap=mosaico_wake_followup_gate_process")
    endif()
endif()


target_compile_definitions(${COMPONENT_LIB} PRIVATE
    MOSAICO_PRODUCT_DESCRIPTOR_GETTER=${MOSAICO_PRODUCT_DESCRIPTOR_GETTER}
    MP_FONT_USE_FREETYPE=1)
if(MOSAICO_PRODUCT_BOARD_CONFIG_GETTER)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        MOSAICO_PRODUCT_BOARD_CONFIG_GETTER=${MOSAICO_PRODUCT_BOARD_CONFIG_GETTER})
endif()

# Keep the app within the retained 7 MiB partition while optimizing hot paths separately.
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
# Compile hot 3D software rasterizer, font renderer & icon blit at -O3
# (mosaico_gfx, mosaico_dsp, and mosaico_audio carry their own -O3 flags in the SDK)
set_source_files_properties(
    "${CMAKE_CURRENT_LIST_DIR}/core/scene3d/mesh.c"
    "${CMAKE_CURRENT_LIST_DIR}/core/scene3d/scene.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/desk/supercar/robot.c"
    "${CMAKE_CURRENT_LIST_DIR}/core/scene3d/car_lighting.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/desk/supercar/car.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/games/cube/cube.c"
    "${CMAKE_CURRENT_LIST_DIR}/core/mp_assets.c"
    "${CMAKE_CURRENT_LIST_DIR}/core/mp_font.c"
    "${CMAKE_CURRENT_LIST_DIR}/core/mp_icons.c"
    "${CMAKE_CURRENT_LIST_DIR}/core/mp_ui.c"
    "${CMAKE_CURRENT_LIST_DIR}/shell/mp_sessions.c"
    "${CMAKE_CURRENT_LIST_DIR}/product_content_adapter.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/core/app_weather.c"
    PROPERTIES COMPILE_OPTIONS "-O3;-fno-math-errno"
)
# Compile large per-pixel app files at -O2 (avoids -O3 code-size bloat while keeping fast loops)
set_source_files_properties(
    "${CMAKE_CURRENT_LIST_DIR}/apps/tools/app_decision.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/tools/app_signal_radar.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/games/app_gold_miner.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/games/app_pinball_maze.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/focus/app_breathe.c"
    PROPERTIES COMPILE_OPTIONS "-O2;-fno-math-errno"
)
# 3D renderer uses strictly finite coordinates; drop GCC 16 gnu23 __issignalingf
# calls on fminf/fmaxf and lower lrintf/sqrtf directly to single RV32F ops.
set_property(SOURCE
    "${CMAKE_CURRENT_LIST_DIR}/core/scene3d/mesh.c"
    "${CMAKE_CURRENT_LIST_DIR}/core/scene3d/car_lighting.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/desk/supercar/car.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/desk/supercar/robot.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/desk/supercar/app.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/desk/supercar/speech.c"
    "${CMAKE_CURRENT_LIST_DIR}/apps/games/cube/cube.c"
    APPEND PROPERTY COMPILE_OPTIONS "-fno-math-errno" "-ffinite-math-only"
)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    # The core and product share the one generated composed scene.
    idf_component_get_property(_mosaico_core_binary mosaico_core COMPONENT_LIB)
    get_target_property(_mosaico_core_binary_dir ${_mosaico_core_binary} BINARY_DIR)
    target_include_directories(${COMPONENT_LIB} PRIVATE
        "${_mosaico_core_binary_dir}/gsp_system/gen"
        "${_mosaico_core_binary_dir}/gsp_system/gen/scene0")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MOSAICO_PRODUCT_SCENE=1)
    add_dependencies(${COMPONENT_LIB} mosaico_system_gsp_bundle)
endif()
