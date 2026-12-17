# SPDX-License-Identifier: Apache-2.0
# Build-private ESP32-S31 DVP camera, video, sensor, I2C, and soft-reset patches.
# All transformed files are emitted into ${CMAKE_BINARY_DIR}/pocket_cam_patches/
# so shared ESP-IDF and managed_components trees are never modified in place.

include_guard(GLOBAL)

idf_build_get_property(_pocket_cam_python PYTHON)
set(_pocket_patch_tools "${CMAKE_CURRENT_LIST_DIR}/../build_patches")
set(_pocket_patch_root "${CMAKE_BINARY_DIR}/pocket_cam_patches")

set_property(GLOBAL PROPERTY POCKET_PATCH_OUTPUTS "")
set_property(GLOBAL PROPERTY POCKET_PATCH_TARGETS "")

function(_pocket_replace_target_source target old_source new_source label)
    get_target_property(_sources ${target} SOURCES)
    list(FIND _sources "${old_source}" _index)
    if(_index LESS 0)
        message(FATAL_ERROR "pocket_camera_patches: ${target} no longer contains ${label} (${old_source})")
    endif()
    list(REMOVE_AT _sources ${_index})
    list(APPEND _sources "${new_source}")
    set_property(TARGET ${target} PROPERTY SOURCES "${_sources}")
    set_property(GLOBAL APPEND PROPERTY POCKET_PATCH_TARGETS "${target}")
endfunction()

function(_pocket_run_patch_now label)
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE _rc
        ERROR_VARIABLE _err
        ERROR_STRIP_TRAILING_WHITESPACE
    )
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "pocket_camera_patches: ${label} failed: ${_err}")
    endif()
endfunction()

function(_pocket_register_patch label output)
    cmake_parse_arguments(_P "" "" "DEPENDS;COMMAND" ${ARGN})
    get_filename_component(_out_dir "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${_out_dir}")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND ${_P_COMMAND}
        DEPENDS ${_P_DEPENDS}
        COMMENT "Patching ${label}"
        VERBATIM
    )
    set_source_files_properties("${output}" PROPERTIES GENERATED TRUE)
    set_property(GLOBAL APPEND PROPERTY POCKET_PATCH_OUTPUTS "${output}")
endfunction()

function(_pocket_run_patch label)
    set(_out "")
    set(_deps "")
    set(_args ${ARGN})
    list(LENGTH _args _argc)
    set(_i 0)
    while(_i LESS _argc)
        list(GET _args ${_i} _tok)
        if(_i EQUAL 1 AND _tok MATCHES "\\.py$")
            list(APPEND _deps "${_tok}")
        elseif(_tok STREQUAL "--output")
            math(EXPR _i "${_i} + 1")
            list(GET _args ${_i} _out)
        elseif(_tok STREQUAL "--source" OR _tok STREQUAL "--extension" OR _tok STREQUAL "--trace-inc")
            math(EXPR _i "${_i} + 1")
            list(GET _args ${_i} _dep)
            list(APPEND _deps "${_dep}")
        endif()
        math(EXPR _i "${_i} + 1")
    endwhile()
    if(NOT _out)
        message(FATAL_ERROR "pocket_camera_patches: ${label} missing --output")
    endif()
    if(DEFINED _POCKET_EXTRA_PATCH_DEPS)
        list(APPEND _deps ${_POCKET_EXTRA_PATCH_DEPS})
    endif()
    _pocket_register_patch("${label}" "${_out}" DEPENDS ${_deps} COMMAND ${ARGN})
endfunction()

# ------------------------------------------------------------------------------
# 1. esp_driver_cam: DVP frame-tail stability + S31 DMA burst/EOF drain/fault
#    guard/resume + esp_cam_ctlr_dvp_deinit PERIPH_RCC_RELEASE_ATOMIC fix.
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_cam_dir esp_driver_cam COMPONENT_DIR)
idf_component_get_property(_pocket_cam_lib esp_driver_cam COMPONENT_LIB)

target_compile_definitions(${_pocket_cam_lib} PRIVATE FACTORY_CAMERA_SIGNAL_TRACE=0)

set(_pocket_dvp_stability_tool "${_pocket_patch_tools}/patch_dvp_stability.py")
set(_pocket_dvp_dma_tool "${_pocket_patch_tools}/patch_camera_dma.py")

set(_pocket_dvp_priv_inc "${_pocket_patch_root}/esp_driver_cam/dvp/private_include")
set(_pocket_dvp_dma_h_orig "${_pocket_cam_dir}/dvp/private_include/esp_cam_ctlr_dvp_dma.h")
set(_pocket_dvp_dma_h_gen "${_pocket_dvp_priv_inc}/esp_cam_ctlr_dvp_dma.h")
set(_pocket_dvp_cam_h_orig "${_pocket_cam_dir}/dvp/private_include/esp_cam_ctlr_dvp_cam.h")
set(_pocket_dvp_cam_h_copy "${_pocket_dvp_priv_inc}/esp_cam_ctlr_dvp_cam.h")

set(_pocket_dvp_gdma_orig "${_pocket_cam_dir}/dvp/src/esp_cam_ctlr_dvp_gdma.c")
set(_pocket_dvp_gdma_stage1 "${_pocket_patch_root}/esp_driver_cam/stage1/esp_cam_ctlr_dvp_gdma.c")
set(_pocket_dvp_gdma_gen "${_pocket_patch_root}/esp_driver_cam/esp_cam_ctlr_dvp_gdma.c")

set(_pocket_dvp_cam_orig "${_pocket_cam_dir}/dvp/src/esp_cam_ctlr_dvp_cam.c")
set(_pocket_dvp_cam_stage1 "${_pocket_patch_root}/esp_driver_cam/stage1/esp_cam_ctlr_dvp_cam.c")
set(_pocket_dvp_cam_gen "${_pocket_patch_root}/esp_driver_cam/esp_cam_ctlr_dvp_cam.c")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_pocket_dvp_cam_h_orig}"
)
set_property(GLOBAL APPEND PROPERTY POCKET_PATCH_TARGETS "${_pocket_cam_lib}")

_pocket_run_patch("esp_cam_ctlr_dvp_dma.h stability"
    "${_pocket_cam_python}" "${_pocket_dvp_stability_tool}"
    --kind header --source "${_pocket_dvp_dma_h_orig}" --output "${_pocket_dvp_dma_h_gen}"
)
# Mirror esp_cam_ctlr_dvp_cam.h beside the patched esp_cam_ctlr_dvp_dma.h so
# its quoted #include "esp_cam_ctlr_dvp_dma.h" resolves to our patched header.
configure_file("${_pocket_dvp_cam_h_orig}" "${_pocket_dvp_cam_h_copy}" COPYONLY)
target_include_directories(${_pocket_cam_lib} BEFORE PRIVATE "${_pocket_dvp_priv_inc}")

_pocket_run_patch("esp_cam_ctlr_dvp_gdma.c stability"
    "${_pocket_cam_python}" "${_pocket_dvp_stability_tool}"
    --kind gdma --source "${_pocket_dvp_gdma_orig}" --output "${_pocket_dvp_gdma_stage1}"
)
_pocket_run_patch("esp_cam_ctlr_dvp_gdma.c S31 DMA"
    "${_pocket_cam_python}" "${_pocket_dvp_dma_tool}"
    --source "${_pocket_dvp_gdma_stage1}" --output "${_pocket_dvp_gdma_gen}"
)
_pocket_replace_target_source(${_pocket_cam_lib} "${_pocket_dvp_gdma_orig}" "${_pocket_dvp_gdma_gen}" "esp_cam_ctlr_dvp_gdma.c")

_pocket_run_patch("esp_cam_ctlr_dvp_cam.c stability"
    "${_pocket_cam_python}" "${_pocket_dvp_stability_tool}"
    --kind controller --source "${_pocket_dvp_cam_orig}" --output "${_pocket_dvp_cam_stage1}"
)
_pocket_run_patch("esp_cam_ctlr_dvp_cam.c S31 controller"
    "${_pocket_cam_python}" "${_pocket_dvp_dma_tool}" --controller
    --source "${_pocket_dvp_cam_stage1}" --output "${_pocket_dvp_cam_gen}"
)
_pocket_replace_target_source(${_pocket_cam_lib} "${_pocket_dvp_cam_orig}" "${_pocket_dvp_cam_gen}" "esp_cam_ctlr_dvp_cam.c")

# ------------------------------------------------------------------------------
# 2. espressif__esp_video: safe hot-unplug common_video_stop_impl.
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_video_dir espressif__esp_video COMPONENT_DIR)
idf_component_get_property(_pocket_video_lib espressif__esp_video COMPONENT_LIB)

target_compile_definitions(${_pocket_video_lib} PRIVATE FACTORY_CAMERA_SIGNAL_TRACE=0)

set(_pocket_video_trace_inc "${_pocket_patch_tools}/factory_camera_sensor_trace.inc")
set(_pocket_video_orig "${_pocket_video_dir}/src/device/esp_video_device_common.c")
set(_pocket_video_gen "${_pocket_patch_root}/esp_video/esp_video_device_common.c")

_pocket_run_patch("esp_video_device_common.c shutdown order"
    "${_pocket_cam_python}" "${_pocket_dvp_dma_tool}" --video
    --trace-inc "${_pocket_video_trace_inc}"
    --source "${_pocket_video_orig}" --output "${_pocket_video_gen}"
)
_pocket_replace_target_source(${_pocket_video_lib} "${_pocket_video_orig}" "${_pocket_video_gen}" "esp_video_device_common.c")

# ------------------------------------------------------------------------------
# 3. espressif__esp_cam_sensor: SC101IOT power sequence & OV3640 stream stop.
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_sensor_dir espressif__esp_cam_sensor COMPONENT_DIR)
idf_component_get_property(_pocket_sensor_lib espressif__esp_cam_sensor COMPONENT_LIB)

set(_pocket_power_tool "${_pocket_patch_tools}/patch_camera_power.py")
set(_pocket_power_inc "${_pocket_patch_tools}/factory_camera_power.inc")
set(_pocket_sc101_orig "${_pocket_sensor_dir}/sensors/sc101iot/sc101iot.c")
set(_pocket_sc101_gen "${_pocket_patch_root}/esp_cam_sensor/sc101iot.c")
set(_pocket_ov3640_orig "${_pocket_sensor_dir}/sensors/ov3640/ov3640.c")
set(_pocket_ov3640_gen "${_pocket_patch_root}/esp_cam_sensor/ov3640.c")

_pocket_run_patch("sc101iot.c CameraBoard power sequence"
    "${_pocket_cam_python}" "${_pocket_power_tool}"
    --source "${_pocket_sc101_orig}" --extension "${_pocket_power_inc}" --output "${_pocket_sc101_gen}"
)
_pocket_replace_target_source(${_pocket_sensor_lib} "${_pocket_sc101_orig}" "${_pocket_sc101_gen}" "sc101iot.c")

_pocket_run_patch("ov3640.c stream-start ordering"
    "${_pocket_cam_python}" "${_pocket_power_tool}" --ov3640
    --source "${_pocket_ov3640_orig}" --output "${_pocket_ov3640_gen}"
)
_pocket_replace_target_source(${_pocket_sensor_lib} "${_pocket_ov3640_orig}" "${_pocket_ov3640_gen}" "ov3640.c")

# ------------------------------------------------------------------------------
# 4. esp_driver_i2c: clear stale contains_read & intr mask before probe/transfer.
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_i2c_dir esp_driver_i2c COMPONENT_DIR)
idf_component_get_property(_pocket_i2c_lib esp_driver_i2c COMPONENT_LIB)

set(_pocket_i2c_tool "${_pocket_patch_tools}/patch_i2c_lifecycle.py")
set(_pocket_i2c_orig "${_pocket_i2c_dir}/i2c_master.c")
set(_pocket_i2c_gen "${_pocket_patch_root}/esp_driver_i2c/i2c_master.c")

_pocket_run_patch("i2c_master.c lifecycle"
    "${_pocket_cam_python}" "${_pocket_i2c_tool}"
    --source "${_pocket_i2c_orig}" --output "${_pocket_i2c_gen}"
)
_pocket_replace_target_source(${_pocket_i2c_lib} "${_pocket_i2c_orig}" "${_pocket_i2c_gen}" "i2c_master.c")
# i2c_private.h lives beside the original source, outside public includes.
target_include_directories(${_pocket_i2c_lib} PRIVATE "${_pocket_i2c_dir}")

# ------------------------------------------------------------------------------
# 5. esp_system: abort active AXI GDMA / DMA2D channels before S31 soft reset.
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_sys_dir esp_system COMPONENT_DIR)
idf_component_get_property(_pocket_sys_lib esp_system COMPONENT_LIB)

set(_pocket_restart_tool "${_pocket_patch_tools}/patch_restart_dma.py")
set(_pocket_restart_orig "${_pocket_sys_dir}/port/soc/esp32s31/system_internal.c")
set(_pocket_restart_gen "${_pocket_patch_root}/esp_system/port/soc/esp32s31/system_internal.c")

_pocket_run_patch("system_internal.c S31 restart DMA abort"
    "${_pocket_cam_python}" "${_pocket_restart_tool}"
    --source "${_pocket_restart_orig}" --output "${_pocket_restart_gen}"
)
_pocket_replace_target_source(${_pocket_sys_lib} "${_pocket_restart_orig}" "${_pocket_restart_gen}" "system_internal.c")

# ------------------------------------------------------------------------------
# 6. esp-mosaico-bsp: preserve APLL clock source through esp_codec_dev_open().
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_bsp_dir esp-mosaico-bsp COMPONENT_DIR)
idf_component_get_property(_pocket_bsp_lib esp-mosaico-bsp COMPONENT_LIB)

set(_pocket_audio_hifi_tool "${_pocket_patch_tools}/patch_audio_hifi.py")
set(_pocket_bsp_audio_orig "${_pocket_bsp_dir}/onboard/audio.c")
set(_pocket_bsp_audio_gen "${_pocket_patch_root}/esp-mosaico-bsp/onboard/audio.c")

_pocket_run_patch("esp-mosaico-bsp audio.c APLL clk_src"
    "${_pocket_cam_python}" "${_pocket_audio_hifi_tool}"
    --kind bsp_audio --source "${_pocket_bsp_audio_orig}" --output "${_pocket_bsp_audio_gen}"
)
_pocket_replace_target_source(${_pocket_bsp_lib} "${_pocket_bsp_audio_orig}" "${_pocket_bsp_audio_gen}" "onboard/audio.c")
target_include_directories(${_pocket_bsp_lib} BEFORE PRIVATE "${_pocket_bsp_dir}/onboard")

# ------------------------------------------------------------------------------
# 7. mosaico_board: APLL MCLK, Class-D PA auto-gating, DAC soft-ramp, hw_gain curve.
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_board_dir mosaico_board COMPONENT_DIR)
idf_component_get_property(_pocket_board_lib mosaico_board COMPONENT_LIB)

set(_pocket_board_audio_orig "${_pocket_board_dir}/src/board_audio.c")
set(_pocket_board_audio_gen "${_pocket_patch_root}/mosaico_board/src/board_audio.c")
set(_pocket_mic_patch "${_pocket_patch_tools}/board_mic_tap.patch")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_pocket_board_audio_orig}"
    "${_pocket_board_dir}/include/mosaico_board_product.h"
    "${_pocket_mic_patch}"
)

# Upstream 8.2 lacks the read-only microphone tap used by Pocket DSP. Some
# development checkouts already supply it. Normalize only the exact upstream
# pair, then let the existing Hi-Fi patcher verify its input digest as usual.
file(SHA256 "${_pocket_board_audio_orig}" _pocket_audio_hash)
if(_pocket_audio_hash STREQUAL "b149d84784210fa46e344f5cfd4e1734219aa854d02b8e141327813224b682aa")
    file(SHA256 "${_pocket_board_dir}/include/mosaico_board_product.h" _pocket_header_hash)
    if(NOT _pocket_header_hash STREQUAL "69544a17e223b328ba6653d98f895f97aa7b81237e2a424d69866ace7e683018")
        message(FATAL_ERROR "Unexpected mosaico_board_product.h for the Pocket microphone tap")
    endif()
    find_package(Git REQUIRED)
    set(_tap "${_pocket_patch_root}/mic_tap")
    foreach(_file IN ITEMS include/mosaico_board_product.h src/board_audio.c)
        configure_file("${_pocket_board_dir}/${_file}" "${_tap}/${_file}" COPYONLY)
    endforeach()
    _pocket_run_patch_now("mosaico_board microphone tap"
        "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${_pocket_patch_root}"
        "${GIT_EXECUTABLE}" -C "${_tap}" apply --unidiff-zero "${_pocket_mic_patch}")
    set(_pocket_board_audio_input "${_tap}/src/board_audio.c")
    # Keep both quoted includes in the same directory to avoid duplicate declarations.
    set(_tap_include "${_pocket_patch_root}/mosaico_board/include")
    configure_file("${_tap}/include/mosaico_board_product.h" "${_tap_include}/mosaico_board_product.h" COPYONLY)
    configure_file("${_pocket_board_dir}/include/mosaico_board.h" "${_tap_include}/mosaico_board.h" COPYONLY)
    idf_component_get_property(_pocket_main_lib main COMPONENT_LIB)
    target_include_directories(${_pocket_main_lib} BEFORE PRIVATE "${_tap_include}")
    target_include_directories(${_pocket_board_lib} BEFORE PRIVATE "${_tap_include}")
else()
    set(_pocket_board_audio_input "${_pocket_board_audio_orig}")
endif()
_pocket_run_patch("mosaico_board board_audio.c Hi-Fi & anti-pop"
    "${_pocket_cam_python}" "${_pocket_audio_hifi_tool}"
    --kind board_audio --source "${_pocket_board_audio_input}" --output "${_pocket_board_audio_gen}"
)
_pocket_replace_target_source(${_pocket_board_lib} "${_pocket_board_audio_orig}" "${_pocket_board_audio_gen}" "src/board_audio.c")
target_include_directories(${_pocket_board_lib} BEFORE PRIVATE "${_pocket_board_dir}/src")

# ------------------------------------------------------------------------------
# 8. mosaico_core: Pocket runtime UX bridges, modal gesture/HUD/drawer isolation,
#    and post-Wi-Fi XiaoZhi binding resume.
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_core_dir mosaico_core COMPONENT_DIR)
idf_component_get_property(_pocket_core_lib mosaico_core COMPONENT_LIB)

set(_pocket_runtime_ux_tool "${_pocket_patch_tools}/patch_runtime_ux.py")

set(_pocket_core_entries
    "voice:mosaico_runtime_voice.c"
    "panel:mosaico_runtime_panel.c"
    "runtime:mosaico_runtime.c"
    "state_blob:mosaico_state_blob.c"
    "gesture:mosaico_runtime_gesture.c"
    "scheduler:mosaico_runtime_scheduler.c"
)
if(EXISTS "${_pocket_core_dir}/src/mosaico_runtime_setup.c")
    # Native setup now routes activation on demand, without the old boot flow.
    if(NOT MOSAICO_WITH_WIFI_SETUP_UI OR NOT MOSAICO_WITH_XIAOZHI_SETUP_UI)
        message(FATAL_ERROR "Pocket requires Wi-Fi and XiaoZhi setup")
    endif()
else()
    list(APPEND _pocket_core_entries "boot_prov:mosaico_runtime_boot_prov.c")
endif()
# Keep the shared framework checkout read-only.
set(_pocket_vibe_orig "${_pocket_board_dir}/src/board_vibe_shared.c")
set(_pocket_vibe_gen "${_pocket_patch_root}/mosaico_board/src/board_vibe_shared.c")
_pocket_run_patch("mosaico_board Vibe preferences"
    "${_pocket_cam_python}" "${_pocket_runtime_ux_tool}"
    --kind vibe --source "${_pocket_vibe_orig}" --output "${_pocket_vibe_gen}")
_pocket_replace_target_source(${_pocket_board_lib} "${_pocket_vibe_orig}" "${_pocket_vibe_gen}" "src/board_vibe_shared.c")
set(_pocket_bstore_orig "${_pocket_board_dir}/src/board_store.c")
set(_pocket_bstore_gen "${_pocket_patch_root}/mosaico_board/src/board_store.c")
_pocket_run_patch("mosaico_board unified NVS namespace"
    "${_pocket_cam_python}" "${_pocket_runtime_ux_tool}"
    --kind board_store --source "${_pocket_bstore_orig}" --output "${_pocket_bstore_gen}")
_pocket_replace_target_source(${_pocket_board_lib} "${_pocket_bstore_orig}" "${_pocket_bstore_gen}" "src/board_store.c")

foreach(_pocket_core_entry IN LISTS _pocket_core_entries)
    string(REPLACE ":" ";" _pocket_core_parts "${_pocket_core_entry}")
    list(GET _pocket_core_parts 0 _pocket_core_kind)
    list(GET _pocket_core_parts 1 _pocket_core_file)
    set(_pocket_core_orig "${_pocket_core_dir}/src/${_pocket_core_file}")
    set(_pocket_core_gen "${_pocket_patch_root}/mosaico_core/src/${_pocket_core_file}")
    _pocket_run_patch("mosaico_core ${_pocket_core_file} runtime UX"
        "${_pocket_cam_python}" "${_pocket_runtime_ux_tool}"
        --kind "${_pocket_core_kind}" --source "${_pocket_core_orig}" --output "${_pocket_core_gen}"
    )
    _pocket_replace_target_source(${_pocket_core_lib} "${_pocket_core_orig}" "${_pocket_core_gen}" "src/${_pocket_core_file}")
endforeach()
target_include_directories(${_pocket_core_lib} BEFORE PRIVATE "${_pocket_core_dir}/src")

# Local camera taps can use an initialized session without a voice turn.
idf_component_get_property(_pocket_chat_dir espressif__esp_xiaozhi COMPONENT_DIR)
idf_component_get_property(_pocket_chat_lib espressif__esp_xiaozhi COMPONENT_LIB)
set(_pocket_chat_orig "${_pocket_chat_dir}/src/esp_xiaozhi_chat.c")
set(_pocket_chat_gen "${_pocket_patch_root}/xiaozhi/esp_xiaozhi_chat.c")
set(_POCKET_EXTRA_PATCH_DEPS "${_pocket_patch_tools}/camera_session.inc")
_pocket_run_patch("XiaoZhi camera session"
    "${_pocket_cam_python}" "${_pocket_runtime_ux_tool}"
    --kind camera_session --source "${_pocket_chat_orig}" --output "${_pocket_chat_gen}")
unset(_POCKET_EXTRA_PATCH_DEPS)
_pocket_replace_target_source(${_pocket_chat_lib} "${_pocket_chat_orig}" "${_pocket_chat_gen}" "src/esp_xiaozhi_chat.c")

# A product text prompt needs a reply timeout, never the microphone silence timeout.
idf_component_get_property(_pocket_voice_dir mosaico_voice COMPONENT_DIR)
idf_component_get_property(_pocket_voice_lib mosaico_voice COMPONENT_LIB)
set(_pocket_voice_orig "${_pocket_voice_dir}/src/mosaico_voice_session.c")
set(_pocket_voice_gen "${_pocket_patch_root}/mosaico_voice/src/mosaico_voice_session.c")
_pocket_run_patch("mosaico_voice product text turn"
    "${_pocket_cam_python}" "${_pocket_runtime_ux_tool}"
    --kind text_prompt --source "${_pocket_voice_orig}" --output "${_pocket_voice_gen}"
)
_pocket_replace_target_source(${_pocket_voice_lib} "${_pocket_voice_orig}" "${_pocket_voice_gen}" "src/mosaico_voice_session.c")

# ------------------------------------------------------------------------------
# 9. esp-mosaico-bsp display.c + esp_lcd esp_lcd_panel_io_spi.c:
#    Raise QSPI trans_queue_depth to 16 and align chunk size to 30,720 B (32 lines)
#    so a full 480x480 frame enqueues non-blocking without mid-frame TE overruns.
# ------------------------------------------------------------------------------
set(_pocket_disp_perf_tool "${_pocket_patch_tools}/patch_display_perf.py")
set(_pocket_bsp_disp_orig "${_pocket_bsp_dir}/onboard/display.c")
set(_pocket_bsp_disp_gen "${_pocket_patch_root}/esp-mosaico-bsp/onboard/display.c")

_pocket_run_patch("esp-mosaico-bsp display.c QSPI queue depth 16"
    "${_pocket_cam_python}" "${_pocket_disp_perf_tool}"
    --kind bsp_display --source "${_pocket_bsp_disp_orig}" --output "${_pocket_bsp_disp_gen}"
)
_pocket_replace_target_source(${_pocket_bsp_lib} "${_pocket_bsp_disp_orig}" "${_pocket_bsp_disp_gen}" "onboard/display.c")

idf_component_get_property(_pocket_lcd_dir esp_lcd COMPONENT_DIR)
idf_component_get_property(_pocket_lcd_lib esp_lcd COMPONENT_LIB)
set(_pocket_lcd_spi_orig "${_pocket_lcd_dir}/spi/esp_lcd_panel_io_spi.c")
set(_pocket_lcd_spi_gen "${_pocket_patch_root}/esp_lcd/spi/esp_lcd_panel_io_spi.c")

_pocket_run_patch("esp_lcd esp_lcd_panel_io_spi.c 30720B aligned chunk"
    "${_pocket_cam_python}" "${_pocket_disp_perf_tool}"
    --kind lcd_io_spi --source "${_pocket_lcd_spi_orig}" --output "${_pocket_lcd_spi_gen}"
)
_pocket_replace_target_source(${_pocket_lcd_lib} "${_pocket_lcd_spi_orig}" "${_pocket_lcd_spi_gen}" "spi/esp_lcd_panel_io_spi.c")
target_include_directories(${_pocket_lcd_lib} BEFORE PRIVATE "${_pocket_lcd_dir}/spi")

# ------------------------------------------------------------------------------
# 10. Keep encoded MCP page metrics without touching Vision credentials.
# ------------------------------------------------------------------------------
set(_pocket_mcp_tool "${_pocket_patch_tools}/patch_mcp_metrics.py")

idf_component_get_property(_pocket_mcp_sdk_dir espressif__mcp-c-sdk COMPONENT_DIR)
idf_component_get_property(_pocket_mcp_sdk_lib espressif__mcp-c-sdk COMPONENT_LIB)
set(_pocket_mcp_engine_orig "${_pocket_mcp_sdk_dir}/src/esp_mcp_engine.c")
set(_pocket_mcp_engine_gen "${_pocket_patch_root}/mcp_c_sdk/src/esp_mcp_engine.c")

_pocket_run_patch("mcp-c-sdk esp_mcp_engine.c page metrics"
    "${_pocket_cam_python}" "${_pocket_mcp_tool}"
    --source "${_pocket_mcp_engine_orig}" --output "${_pocket_mcp_engine_gen}"
)
_pocket_replace_target_source(${_pocket_mcp_sdk_lib} "${_pocket_mcp_engine_orig}" "${_pocket_mcp_engine_gen}" "src/esp_mcp_engine.c")
target_include_directories(${_pocket_mcp_sdk_lib} BEFORE PRIVATE "${_pocket_mcp_sdk_dir}/src")

# ------------------------------------------------------------------------------
# 11. mosaico_fonts: share already-mmap'd `font` partition (6,651 CJK glyphs)
#     with mp_font.c fallback resolver (zero duplicate MMU pages, zero SRAM).
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_fonts_dir mosaico_fonts COMPONENT_DIR)
idf_component_get_property(_pocket_fonts_lib mosaico_fonts COMPONENT_LIB)

set(_pocket_font_mmap_tool "${_pocket_patch_tools}/patch_font_mmap.py")
set(_pocket_font_orig "${_pocket_fonts_dir}/src/mosaico_gsp_conversation_font.c")
set(_pocket_font_gen "${_pocket_patch_root}/mosaico_fonts/src/mosaico_gsp_conversation_font.c")

_pocket_run_patch("mosaico_fonts conversation_font shared mmap bridge"
    "${_pocket_cam_python}" "${_pocket_font_mmap_tool}"
    --source "${_pocket_font_orig}" --output "${_pocket_font_gen}"
)
_pocket_replace_target_source(${_pocket_fonts_lib} "${_pocket_font_orig}" "${_pocket_font_gen}" "src/mosaico_gsp_conversation_font.c")
target_include_directories(${_pocket_fonts_lib} BEFORE PRIVATE "${_pocket_fonts_dir}/src")

# ------------------------------------------------------------------------------
# 12. joltwallet__littlefs: apply the framework's audited LittleFS NAND
#     grow-smaller guard so Recovery-formatted SPI NAND volumes whose
#     wear-leveled logical block count grew mount cleanly and expand in place.
# ------------------------------------------------------------------------------
idf_build_get_property(_pocket_build_comps BUILD_COMPONENTS)
if("espressif__spi_nand_flash" IN_LIST _pocket_build_comps)
    idf_component_get_property(_pocket_nand_dir espressif__spi_nand_flash COMPONENT_DIR)
    idf_component_get_property(_pocket_nand_lib espressif__spi_nand_flash COMPONENT_LIB)
    # Build the Dhara query together with its private driver type.
    set(_pocket_dhara_src "${_pocket_nand_dir}/src/dhara_glue.c")
    get_target_property(_pocket_nand_srcs ${_pocket_nand_lib} SOURCES)
    if("src/dhara_glue.c" IN_LIST _pocket_nand_srcs)
        set(_pocket_dhara_src "src/dhara_glue.c")
    endif()
    _pocket_replace_target_source(${_pocket_nand_lib} "${_pocket_dhara_src}"
        "${_pocket_patch_tools}/pocket_dhara.c" "src/dhara_glue.c")
    target_include_directories(${_pocket_nand_lib} PRIVATE "${_pocket_nand_dir}/src")
    set_property(SOURCE "${_pocket_nand_dir}/src/spi_nand_oper.c" TARGET_DIRECTORY ${_pocket_nand_lib}
        APPEND PROPERTY COMPILE_OPTIONS "-include" "${_pocket_patch_tools}/pocket_nand_spi.h")
endif()

if("joltwallet__littlefs" IN_LIST _pocket_build_comps AND NOT "esp_claw_runtime" IN_LIST _pocket_build_comps)
    idf_component_get_property(_pocket_lfs_dir joltwallet__littlefs COMPONENT_DIR)
    idf_component_get_property(_pocket_lfs_lib joltwallet__littlefs COMPONENT_LIB)

    set(_pocket_lfs_tool "${MOSAICO_FRAMEWORK_ROOT}/tools/patch_littlefs_grow_guard.py")
    set(_pocket_lfs_patch "${MOSAICO_FRAMEWORK_ROOT}/components/esp_claw_runtime/patches/littlefs-grow-smaller.patch")
    set(_pocket_lfs_orig "${_pocket_lfs_dir}/src/esp_littlefs.c")
    set(_pocket_lfs_guarded "${_pocket_patch_root}/littlefs/src/esp_littlefs_guarded.c")
    set(_pocket_lfs_gen "${_pocket_patch_tools}/pocket_lfs_vfs.c")
    set(_pocket_lfs_core "${_pocket_lfs_dir}/src/littlefs/lfs.c")
    set(_pocket_lfs_wrapper "${_pocket_patch_tools}/pocket_lfs.c")

    set(_POCKET_EXTRA_PATCH_DEPS "${_pocket_lfs_patch}")
    _pocket_run_patch("joltwallet__littlefs NAND grow-smaller guard"
        "${_pocket_cam_python}" "${_pocket_lfs_tool}"
        --source "${_pocket_lfs_orig}" --output "${_pocket_lfs_guarded}"
    )
    unset(_POCKET_EXTRA_PATCH_DEPS)
    set_property(GLOBAL APPEND PROPERTY POCKET_PATCH_TARGETS "${_pocket_lfs_lib}")
    # Both wrappers must inherit the component's per-source LFS_CONFIG flags.
    get_target_property(_pocket_lfs_srcs ${_pocket_lfs_lib} SOURCES)
    set(_pocket_lfs_new_srcs "")
    foreach(_src IN LISTS _pocket_lfs_srcs)
        get_filename_component(_abs "${_src}" ABSOLUTE BASE_DIR "${_pocket_lfs_dir}")
        if(_abs STREQUAL _pocket_lfs_orig)
            set(_wrapper "${_pocket_lfs_gen}")
        elseif(_abs STREQUAL _pocket_lfs_core)
            set(_wrapper "${_pocket_lfs_wrapper}")
        else()
            list(APPEND _pocket_lfs_new_srcs "${_src}")
            continue()
        endif()
        list(APPEND _pocket_lfs_new_srcs "${_wrapper}")
        foreach(_prop COMPILE_FLAGS COMPILE_OPTIONS COMPILE_DEFINITIONS INCLUDE_DIRECTORIES)
            get_source_file_property(_val "${_abs}" TARGET_DIRECTORY ${_pocket_lfs_lib} ${_prop})
            if(NOT _val STREQUAL "NOTFOUND")
                set_source_files_properties("${_wrapper}" TARGET_DIRECTORY ${_pocket_lfs_lib}
                    PROPERTIES ${_prop} "${_val}")
            endif()
        endforeach()
    endforeach()
    if(NOT _pocket_lfs_gen IN_LIST _pocket_lfs_new_srcs OR NOT _pocket_lfs_wrapper IN_LIST _pocket_lfs_new_srcs)
        message(FATAL_ERROR "Pocket requires both esp_littlefs.c and littlefs/lfs.c")
    endif()
    set_property(TARGET ${_pocket_lfs_lib} PROPERTY SOURCES "${_pocket_lfs_new_srcs}")
    target_include_directories(${_pocket_lfs_lib} PRIVATE
        "${_pocket_lfs_dir}/src" "${_pocket_patch_root}/littlefs/src")
endif()

# ------------------------------------------------------------------------------
# 13. esp_driver_spi: skip unused AXI-GDMA RX channel & RX descriptor ring on
#     TX-only SPI2_HOST (CO5300 QSPI LCD) so SPI3_HOST (SPI NAND) + CAM0 (DVP)
#     + GSP async memcpy all fit within ESP32-S31's 3 AXI-GDMA RX channels.
# ------------------------------------------------------------------------------
idf_component_get_property(_pocket_spi_dir esp_driver_spi COMPONENT_DIR)
idf_component_get_property(_pocket_spi_lib esp_driver_spi COMPONENT_LIB)

set(_pocket_spi_tool "${_pocket_patch_tools}/patch_spi2_tx_only_dma.py")
set(_pocket_spi_orig "${_pocket_spi_dir}/src/gpspi/spi_common.c")
set(_pocket_spi_gen "${_pocket_patch_root}/esp_driver_spi/src/gpspi/spi_common.c")

_pocket_run_patch("esp_driver_spi SPI2 TX-only AXI-GDMA RX release"
    "${_pocket_cam_python}" "${_pocket_spi_tool}"
    --source "${_pocket_spi_orig}" --output "${_pocket_spi_gen}"
)
_pocket_replace_target_source(${_pocket_spi_lib} "${_pocket_spi_orig}" "${_pocket_spi_gen}" "src/gpspi/spi_common.c")
target_include_directories(${_pocket_spi_lib} BEFORE PRIVATE "${_pocket_spi_dir}/src/gpspi")

# Keep the QR transfer portal local to the product's private session AP.
set(_portal_patch "${_pocket_patch_tools}/patch_transfer_portal.py")
foreach(name board_network.c board_session_ap.c)
    set(_portal_src "${_pocket_board_dir}/src/${name}")
    set(_portal_out "${_pocket_patch_root}/transfer_portal/${name}")
    _pocket_register_patch("Media portal ${name}" "${_portal_out}"
        DEPENDS "${_portal_patch}" "${_portal_src}"
        COMMAND "${_pocket_cam_python}" "${_portal_patch}" "${_portal_src}" "${_portal_out}")
    _pocket_replace_target_source(${_pocket_board_lib} "${_portal_src}" "${_portal_out}" "${name}")
endforeach()
target_include_directories(${_pocket_board_lib} PRIVATE "${_pocket_board_dir}/src")

# Tap full Wi-Fi scan records (SSID/BSSID/RSSI/channel/security) into the product
# for Signal Radar without mutating the shared framework.
set(_wifi_tap_patch "${_pocket_patch_tools}/patch_wifi_scan_tap.py")
set(_wifi_tap_src "${_pocket_board_dir}/src/board_prov_scan.c")
set(_wifi_tap_out "${_pocket_patch_root}/wifi_scan_tap/board_prov_scan.c")
_pocket_register_patch("Wi-Fi scan tap board_prov_scan.c" "${_wifi_tap_out}"
    DEPENDS "${_wifi_tap_patch}" "${_wifi_tap_src}"
    COMMAND "${_pocket_cam_python}" "${_wifi_tap_patch}" "${_wifi_tap_src}" "${_wifi_tap_out}")
_pocket_replace_target_source(${_pocket_board_lib} "${_wifi_tap_src}" "${_wifi_tap_out}" "board_prov_scan.c")

# ------------------------------------------------------------------------------
# 14. esp_display_present + mosaico_iris: fused rotation-0 RGB565 swap-copy,
#     pre-TE overlapped cache writeback (skipping redundant SPI2 chunk msyncs),
#     and on-demand Iris screenshot snapshot from the active TE compose buffer.
# ------------------------------------------------------------------------------
if("espressif__esp_display_present" IN_LIST _pocket_build_comps AND "mosaico_iris" IN_LIST _pocket_build_comps)
    idf_component_get_property(_pocket_pres_dir espressif__esp_display_present COMPONENT_DIR)
    idf_component_get_property(_pocket_pres_lib espressif__esp_display_present COMPONENT_LIB)
    get_target_property(_pocket_pres_srcs ${_pocket_pres_lib} SOURCES)

    set(_pocket_te_render_rel "src/producer/present_te_render.c")
    set(_pocket_te_render_orig "${_pocket_pres_dir}/${_pocket_te_render_rel}")
    set(_pocket_te_render_gen "${_pocket_patch_root}/esp_display_present/${_pocket_te_render_rel}")
    set(_pocket_te_render_key "${_pocket_te_render_orig}")
    if(_pocket_te_render_rel IN_LIST _pocket_pres_srcs)
        set(_pocket_te_render_key "${_pocket_te_render_rel}")
    endif()

    set(_pocket_te_tx_rel "src/producer/stage/present_te_transport.c")
    set(_pocket_te_tx_orig "${_pocket_pres_dir}/${_pocket_te_tx_rel}")
    set(_pocket_te_tx_gen "${_pocket_patch_root}/esp_display_present/${_pocket_te_tx_rel}")
    set(_pocket_te_tx_key "${_pocket_te_tx_orig}")
    if(_pocket_te_tx_rel IN_LIST _pocket_pres_srcs)
        set(_pocket_te_tx_key "${_pocket_te_tx_rel}")
    endif()

    idf_component_get_property(_pocket_iris_dir mosaico_iris COMPONENT_DIR)
    idf_component_get_property(_pocket_iris_lib mosaico_iris COMPONENT_LIB)
    get_target_property(_pocket_iris_srcs ${_pocket_iris_lib} SOURCES)
    set(_pocket_iris_scr_rel "src/mosaico_iris_screen_gsp.c")
    set(_pocket_iris_scr_orig "${_pocket_iris_dir}/${_pocket_iris_scr_rel}")
    set(_pocket_iris_scr_gen "${_pocket_patch_root}/mosaico_iris/${_pocket_iris_scr_rel}")
    set(_pocket_iris_scr_key "${_pocket_iris_scr_orig}")
    if(_pocket_iris_scr_rel IN_LIST _pocket_iris_srcs)
        set(_pocket_iris_scr_key "${_pocket_iris_scr_rel}")
    endif()

    _pocket_run_patch("esp_display_present present_te_render.c fused swap-copy"
        "${_pocket_cam_python}" "${_pocket_disp_perf_tool}"
        --kind present_te_render --source "${_pocket_te_render_orig}" --output "${_pocket_te_render_gen}"
    )
    _pocket_run_patch("esp_display_present present_te_transport.c pre-TE msync + snap"
        "${_pocket_cam_python}" "${_pocket_disp_perf_tool}"
        --kind present_te_transport --source "${_pocket_te_tx_orig}" --output "${_pocket_te_tx_gen}"
    )
    _pocket_run_patch("mosaico_iris mosaico_iris_screen_gsp.c on-demand snapshot"
        "${_pocket_cam_python}" "${_pocket_disp_perf_tool}"
        --kind mosaico_iris_screen --source "${_pocket_iris_scr_orig}" --output "${_pocket_iris_scr_gen}"
    )
    _pocket_replace_target_source(${_pocket_pres_lib} "${_pocket_te_render_key}" "${_pocket_te_render_gen}" "${_pocket_te_render_rel}")
    _pocket_replace_target_source(${_pocket_pres_lib} "${_pocket_te_tx_key}" "${_pocket_te_tx_gen}" "${_pocket_te_tx_rel}")
    target_include_directories(${_pocket_pres_lib} PRIVATE "${_pocket_pres_dir}/private_include" "${_pocket_pres_dir}/src")
    set_source_files_properties("${_pocket_te_render_gen}" "${_pocket_te_tx_gen}"
        TARGET_DIRECTORY ${_pocket_pres_lib} PROPERTIES COMPILE_OPTIONS "-O3")

    _pocket_replace_target_source(${_pocket_iris_lib} "${_pocket_iris_scr_key}" "${_pocket_iris_scr_gen}" "${_pocket_iris_scr_rel}")
    target_include_directories(${_pocket_iris_lib} PRIVATE "${_pocket_iris_dir}/private" "${_pocket_iris_dir}/src")
endif()

# ------------------------------------------------------------------------------
# 15. mosaico_core + mosaico_board: skip redundant per-boot GSP bundle/font CRC32
#     (both `ota_0` and `font` are SHA256-verified at install time) and bind the
#     runtime + product Home canvas inside esp_gsp_esp_lcd_start_prepared() so
#     the first frame presented on CO5300 is Home with zero blank-screen flash.
# ------------------------------------------------------------------------------
set(_pocket_boot_perf_tool "${_pocket_patch_tools}/patch_boot_perf.py")

get_target_property(_pocket_core_srcs ${_pocket_core_lib} SOURCES)
foreach(_pocket_boot_entry IN ITEMS
        "device_start:src/gsp/mosaico_gsp_device_start.c"
        "runtime_entry:src/gsp/mosaico_gsp_runtime_entry.c")
    string(REPLACE ":" ";" _pocket_boot_parts "${_pocket_boot_entry}")
    list(GET _pocket_boot_parts 0 _pocket_boot_kind)
    list(GET _pocket_boot_parts 1 _pocket_boot_rel)
    set(_pocket_boot_orig "${_pocket_core_dir}/${_pocket_boot_rel}")
    set(_pocket_boot_gen "${_pocket_patch_root}/mosaico_core/${_pocket_boot_rel}")
    set(_pocket_boot_key "${_pocket_boot_orig}")
    if(_pocket_boot_rel IN_LIST _pocket_core_srcs)
        set(_pocket_boot_key "${_pocket_boot_rel}")
    endif()
    _pocket_run_patch("mosaico_core ${_pocket_boot_rel} boot perf"
        "${_pocket_cam_python}" "${_pocket_boot_perf_tool}"
        --kind "${_pocket_boot_kind}" --source "${_pocket_boot_orig}" --output "${_pocket_boot_gen}"
    )
    _pocket_replace_target_source(${_pocket_core_lib} "${_pocket_boot_key}" "${_pocket_boot_gen}" "${_pocket_boot_rel}")
endforeach()
target_include_directories(${_pocket_core_lib} BEFORE PRIVATE "${_pocket_core_dir}/src/gsp")

get_target_property(_pocket_board_srcs ${_pocket_board_lib} SOURCES)
set(_pocket_bstart_rel "src/board_start_gsp.c")
set(_pocket_bstart_orig "${_pocket_board_dir}/${_pocket_bstart_rel}")
set(_pocket_bstart_gen "${_pocket_patch_root}/mosaico_board/${_pocket_bstart_rel}")
set(_pocket_bstart_key "${_pocket_bstart_orig}")
if(_pocket_bstart_rel IN_LIST _pocket_board_srcs)
    set(_pocket_bstart_key "${_pocket_bstart_rel}")
endif()
_pocket_run_patch("mosaico_board ${_pocket_bstart_rel} boot perf"
    "${_pocket_cam_python}" "${_pocket_boot_perf_tool}"
    --kind board_start --source "${_pocket_bstart_orig}" --output "${_pocket_bstart_gen}"
)
_pocket_replace_target_source(${_pocket_board_lib} "${_pocket_bstart_key}" "${_pocket_bstart_gen}" "${_pocket_bstart_rel}")

get_property(_pocket_all_patches GLOBAL PROPERTY POCKET_PATCH_OUTPUTS)
add_custom_target(pocket_apply_patches DEPENDS ${_pocket_all_patches})
get_property(_pocket_all_targets GLOBAL PROPERTY POCKET_PATCH_TARGETS)
list(REMOVE_DUPLICATES _pocket_all_targets)
foreach(_t IN LISTS _pocket_all_targets)
    add_dependencies(${_t} pocket_apply_patches)
endforeach()
