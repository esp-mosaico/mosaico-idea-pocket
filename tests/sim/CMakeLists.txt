# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.16)
project(mosaico_pocket_tests C)
enable_testing()

get_filename_component(PRODUCT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT MOSAICO_FRAMEWORK_ROOT AND NOT "$ENV{MOSAICO_FRAMEWORK_ROOT}" STREQUAL "")
    set(MOSAICO_FRAMEWORK_ROOT "$ENV{MOSAICO_FRAMEWORK_ROOT}")
endif()
if(NOT MOSAICO_FRAMEWORK_ROOT)
    foreach(_fw_cand
        "${PRODUCT_ROOT}/third_party/esp-mosaico-framework"
        "${PRODUCT_ROOT}/../../vibe_coding/esp-mosaico-framework"
        "${PRODUCT_ROOT}/../../../vibe_coding/esp-mosaico-framework")
        if(EXISTS "${_fw_cand}/tools/validate_product_manifest.py")
            get_filename_component(MOSAICO_FRAMEWORK_ROOT "${_fw_cand}" ABSOLUTE)
            break()
        endif()
    endforeach()
endif()
if(NOT EXISTS "${MOSAICO_FRAMEWORK_ROOT}/tools/validate_product_manifest.py")
    message(FATAL_ERROR "Set MOSAICO_FRAMEWORK_ROOT to the selected framework checkout")
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
execute_process(
    COMMAND "${Python3_EXECUTABLE}"
        "${MOSAICO_FRAMEWORK_ROOT}/tools/validate_product_manifest.py"
        "${PRODUCT_ROOT}/product.json" --require-480-profile --strict-fonts
        --emit-cmake "${CMAKE_CURRENT_BINARY_DIR}/mosaico-product-manifest.cmake"
    RESULT_VARIABLE manifest_result)
if(NOT manifest_result EQUAL 0)
    message(FATAL_ERROR "Product manifest validation failed")
endif()
include("${CMAKE_CURRENT_BINARY_DIR}/mosaico-product-manifest.cmake")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${PRODUCT_ROOT}/product.json"
    "${MOSAICO_PRODUCT_COPY_FILE}"
    "${MOSAICO_PRODUCT_LAYOUT_FILE}"
    "${MOSAICO_FRAMEWORK_ROOT}/tools/validate_product_manifest.py")

set(CORE "${MOSAICO_FRAMEWORK_ROOT}/components/mosaico_core")
include("${PRODUCT_ROOT}/tools/cmake/app_catalog.cmake")
list(APPEND MOSAICO_PRODUCT_INCLUDE_DIRS "${CMAKE_BINARY_DIR}/pocket_apps")
set(POCKET_COMMON_SRCS ${POCKET_APP_SOURCES}
    ${MOSAICO_PRODUCT_COMMON_SOURCES}
    ${MOSAICO_PRODUCT_SIMULATOR_SOURCES})
set(POCKET_FONTS_SRC "${PRODUCT_ROOT}/main/generated/mp_fonts_data.c")
set(POCKET_CODE_SRCS ${POCKET_COMMON_SRCS})
list(FILTER POCKET_CODE_SRCS EXCLUDE REGEX "mp_fonts_data\\.c$")
set(POCKET_INCLUDES
    "${MOSAICO_PRODUCT_ADAPTER_INCLUDE_DIR}"
    "${MOSAICO_PRODUCT_CONTRACT_INCLUDE_DIR}"
    ${MOSAICO_PRODUCT_INCLUDE_DIRS}
    "${CORE}/include"
    "${MOSAICO_FRAMEWORK_ROOT}/components/mosaico_board/include"
    "${MOSAICO_FRAMEWORK_ROOT}/components/mosaico_qr/include"
    "${MOSAICO_FRAMEWORK_ROOT}/sim/compat")

set(SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)

# Host QR encoder library (identical to firmware mosaico_qr component)
add_library(mosaico_qr_host STATIC
    "${MOSAICO_FRAMEWORK_ROOT}/components/mosaico_qr/src/mosaico_qr.c"
    "${MOSAICO_FRAMEWORK_ROOT}/components/mosaico_qr/src/mosaico_qr_qrcodegen.c")
set_property(TARGET mosaico_qr_host PROPERTY C_STANDARD 11)
set_property(TARGET mosaico_qr_host PROPERTY POSITION_INDEPENDENT_CODE ON)
target_include_directories(mosaico_qr_host PUBLIC
    "${MOSAICO_FRAMEWORK_ROOT}/components/mosaico_qr/include")

# Compile the generated glyph table once and share across all host targets
add_library(mp_fonts_data_host STATIC "${POCKET_FONTS_SRC}")
set_property(TARGET mp_fonts_data_host PROPERTY C_STANDARD 11)
set_property(TARGET mp_fonts_data_host PROPERTY POSITION_INDEPENDENT_CODE ON)
target_compile_options(mp_fonts_data_host PRIVATE -O2)
target_include_directories(mp_fonts_data_host PUBLIC
    "${PRODUCT_ROOT}/main/generated"
    "${PRODUCT_ROOT}/main/core")

set(HOST_IMG_LIBS "")
if(APPLE)
    set(HOST_IMG_LIBS "-framework ImageIO" "-framework CoreGraphics" "-framework CoreFoundation")
endif()

# Shared ASan+UBSan core library for unit tests
add_library(pocket_test_core STATIC
    "${MOSAICO_PRODUCT_ADAPTER_SOURCE}"
    ${POCKET_CODE_SRCS}
    "${MOSAICO_PRODUCT_CONTRACT_SOURCE}"
    "${CORE}/src/mosaico_content_adapter.c"
    "${CORE}/src/mosaico_product.c"
    "${CORE}/src/mosaico_product_contract.c")
set_property(TARGET pocket_test_core PROPERTY C_STANDARD 11)
target_compile_definitions(pocket_test_core PRIVATE MP_PRODUCT_ASSETS_DIR="${PRODUCT_ROOT}/assets")
target_compile_options(pocket_test_core PRIVATE -Wall -Wextra -Werror -UNDEBUG ${SAN_FLAGS})
target_include_directories(pocket_test_core PUBLIC ${POCKET_INCLUDES})
target_link_libraries(pocket_test_core PUBLIC mp_fonts_data_host mosaico_qr_host ${HOST_IMG_LIBS})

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
# The IDF dependency is available after the first firmware configuration.
set(POCKET_LFS_SRC "${PRODUCT_ROOT}/managed_components/joltwallet__littlefs/src")
if(EXISTS "${POCKET_LFS_SRC}/littlefs/lfs.c")
    pocket_test(photo_lfs_test photo_lfs test_photo_lfs.c
        "${PRODUCT_ROOT}/tools/build_patches/pocket_lfs.c" "${POCKET_LFS_SRC}/littlefs/lfs_util.c")
    target_include_directories(photo_lfs_test PRIVATE
        "${POCKET_LFS_SRC}" "${PRODUCT_ROOT}/tools/build_patches")
else()
    message(WARNING "Skipping photo_lfs_test: ${POCKET_LFS_SRC}/littlefs/lfs.c not found (run an ESP-IDF configure first to populate managed_components)")
endif()
pocket_test(product_adapter_test product_adapter test_product_adapter.c)
pocket_test(mosaico_pocket_test mosaico_pocket test_mosaico_pocket.c)
pocket_test(aquarium_test aquarium_motion test_aquarium.c)
pocket_test(garden_test garden_growth test_garden.c)
pocket_test(bfans_test bilibili_accounts test_bfans.c)
pocket_test(tz_test timezone test_tz.c)
pocket_test(live_feeds_test live_feeds test_live_feeds.c)

# Shared -O2 -fPIC core library reused by both headless renderer and web simulator
set(SIM_CORE_SRCS ${POCKET_CODE_SRCS} "${MOSAICO_PRODUCT_CONTRACT_SOURCE}")
list(FILTER SIM_CORE_SRCS EXCLUDE REGEX "product_board_config\\.c$")
add_library(pocket_sim_core STATIC ${SIM_CORE_SRCS} "${PRODUCT_ROOT}/sim/mp_review.c")
target_include_directories(pocket_sim_core PRIVATE "${PRODUCT_ROOT}/sim")
target_compile_definitions(pocket_sim_core PRIVATE MP_UI_INSPECT=1)
set_property(TARGET pocket_sim_core PROPERTY C_STANDARD 11)
set_property(TARGET pocket_sim_core PROPERTY POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(pocket_sim_core PRIVATE
    MP_PRODUCT_ASSETS_DIR="${PRODUCT_ROOT}/assets"
    MP_BFANS_CACHE_DIR="${CMAKE_CURRENT_BINARY_DIR}"
    MP_SIM_SYSTEM_FONT="${PRODUCT_ROOT}/build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb")
target_compile_options(pocket_sim_core PRIVATE -Wall -Wextra -Werror -O2)
target_include_directories(pocket_sim_core PUBLIC ${POCKET_INCLUDES})
target_link_libraries(pocket_sim_core PUBLIC mp_fonts_data_host mosaico_qr_host ${HOST_IMG_LIBS})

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

# Run Pocket events through the framework's real local rule interpreter.
set(BOARD_ROOT "${MOSAICO_FRAMEWORK_ROOT}/components/mosaico_board")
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
