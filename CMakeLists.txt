# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.22.1)
set(PROJECT_VER "1.3.1")
set(MOSAICO_PRODUCT_SCAFFOLD_REVISION_IMPLEMENTED 5)
set(MOSAICO_BUILD_PROFILE "application" CACHE STRING
    "Application firmware")
string(TOLOWER "${MOSAICO_BUILD_PROFILE}" MOSAICO_BUILD_PROFILE)
if(NOT MOSAICO_BUILD_PROFILE STREQUAL "application")
    message(FATAL_ERROR
        "Unknown MOSAICO_BUILD_PROFILE='${MOSAICO_BUILD_PROFILE}'. "
        "Only application firmware is supported; use the reviewed retained "
        "Recovery from the pinned esp-mosaico-utils bundle.")
endif()
# Reject stale build caches from the removed rollback-test profile.
if(DEFINED MOSAICO_CONFIGURED_BUILD_PROFILE AND
   NOT MOSAICO_CONFIGURED_BUILD_PROFILE STREQUAL MOSAICO_BUILD_PROFILE)
    message(FATAL_ERROR
        "Build directory was configured for "
        "${MOSAICO_CONFIGURED_BUILD_PROFILE}, not ${MOSAICO_BUILD_PROFILE}. "
        "Use a fresh profile-specific build directory.")
endif()
set(MOSAICO_CONFIGURED_BUILD_PROFILE "${MOSAICO_BUILD_PROFILE}" CACHE INTERNAL
    "Mosaico firmware profile bound to this build directory" FORCE)
# New 480 products opt into the migration-time layout and font gates. Older
# scaffold copies remain source-compatible until they adopt this line.
set(MOSAICO_PRODUCT_MIGRATION_480_GATES ON)

# Locate shared setup without copying its implementation into each product.
# Explicit external paths remain subject to the helper's development gate.
set(_mosaico_setup_root "${CMAKE_CURRENT_LIST_DIR}/third_party/mosaico-idea-sdk")
if(MOSAICO_IDEA_SDK_ROOT)
    set(_mosaico_setup_root "${MOSAICO_IDEA_SDK_ROOT}")
elseif(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../../cmake/mosaico_product_setup.cmake")
    set(_mosaico_setup_root "${CMAKE_CURRENT_LIST_DIR}/../..")
elseif(MOSAICO_DEVELOPMENT_EXTERNAL_SDK AND
       NOT EXISTS "${_mosaico_setup_root}/cmake/mosaico_product_setup.cmake" AND
       DEFINED ENV{MOSAICO_IDEA_SDK_ROOT} AND
       NOT "$ENV{MOSAICO_IDEA_SDK_ROOT}" STREQUAL "")
    set(_mosaico_setup_root "$ENV{MOSAICO_IDEA_SDK_ROOT}")
endif()
if(NOT EXISTS "${_mosaico_setup_root}/cmake/mosaico_product_setup.cmake")
    message(FATAL_ERROR
        "No Mosaico IDEA SDK checkout was found. Initialize the pinned "
        "third_party/mosaico-idea-sdk with git submodule update --init --recursive, "
        "or set MOSAICO_IDEA_SDK_ROOT and MOSAICO_DEVELOPMENT_EXTERNAL_SDK=ON "
        "for joint development.")
endif()
include("${_mosaico_setup_root}/cmake/mosaico_product_setup.cmake")
if(MOSAICO_DEVELOPMENT_EXTERNAL_SDK)
    # IDF resolves manifests by physical path. Keep vendor overrides stable
    # across both dependency passes even through aliases such as macOS /tmp.
    get_filename_component(MOSAICO_IDEA_SDK_ROOT "${MOSAICO_IDEA_SDK_ROOT}" REALPATH)
endif()

# Keep generated configuration inside the selected build directory. A fresh
# build therefore proves the baseline defaults instead of reusing stale state
# from a source-tree sdkconfig left by an older baseline.
if(NOT DEFINED SDKCONFIG AND "$ENV{SDKCONFIG}" STREQUAL "")
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
endif()
# Select tracked defaults; an inherited environment must not change the build.
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
if(NOT MOSAICO_DEVELOPMENT_EXTERNAL_SDK)
    # A successful product gitlink verification must also identify every BSP
    # source compiled by the release. External BSP escape hatches belong only
    # to the explicitly labelled joint-development mode above.
    set(MOSAICO_REQUIRE_BUNDLED_BSP ON)
endif()
# Move XiaoZhi MQTT client task stack (6 KiB) to PSRAM; verified zero direct NVS/Flash calls.
set(MOSAICO_MQTT_TASK_STACK_IN_PSRAM ON)
# Compress embedded GSP system bundle (.app.gspb -> .app.gspz, zlib) and inflate
# bit-for-bit into 64-byte-aligned PSRAM via ROM miniz at UI start-up (~1.0 MiB Flash saved).
set(MOSAICO_GSP_COMPRESS_BUNDLE ON)
# Store subsetted 6,653-codepoint SourceHanSansSC OTF in `font` (1.25 MiB vs 3.56 MiB GFB1),
# rasterized on demand via trimmed FreeType over zero-copy flash mmap + tiny 17 KiB GSPZ fallback.
set(MOSAICO_GSP_DYNAMIC_FONT ON)
# Pocket owns its direct Vibe-style Wi-Fi Settings UI (no duplicate SDK portal/QR jump).
set(MOSAICO_WITH_WIFI_SETUP_UI OFF CACHE BOOL "Pocket owns direct Wi-Fi settings" FORCE)
set(MOSAICO_WITH_XIAOZHI_SETUP_UI ON CACHE BOOL "Pocket voice activation" FORCE)
include("${MOSAICO_IDEA_SDK_ROOT}/cmake/mosaico_baseline.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/app_catalog.cmake")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include("${MOSAICO_IDEA_SDK_ROOT}/cmake/mosaico_retained_recovery_flash_guard.cmake")
project(mosaico_mosaico_pocket)

# Check that this application satisfies the esp-mosaico-utils Recovery
# contract (layout 2m-v2). Routine installation uses `mosaico.py iris
# app-update`, which leaves the retained Recovery intact.
include("${MOSAICO_IDEA_SDK_ROOT}/cmake/mosaico_recovery_image.cmake")
mosaico_add_recovery_image()

# Package every manifest-declared asset into the dedicated mmap partition and
# fail the build when the linked application or static internal RAM exceeds
# the product's declared hard budget.
include("${MOSAICO_IDEA_SDK_ROOT}/cmake/mosaico_product_artifacts.cmake")
mosaico_configure_product_artifacts("${CMAKE_CURRENT_LIST_DIR}/product.json")

# `system-update-bundle` for `mosaico.py iris system-update`: partition table,
# application and the product_assets image when the product declares assets.
include("${MOSAICO_IDEA_SDK_ROOT}/cmake/mosaico_system_update.cmake")
# Use the active IDF environment on a fresh checkout, without overriding an
# explicitly selected ESP-Iris interpreter or relying on a prior CMake cache.
if(NOT DEFINED ESP_IRIS_PYTHON AND NOT DEFINED ENV{ESP_IRIS_PYTHON})
    idf_build_get_property(ESP_IRIS_PYTHON PYTHON)
endif()
mosaico_add_system_update_bundle()
