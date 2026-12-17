# SPDX-License-Identifier: Apache-2.0
idf_component_register(
    SRCS
        "mosaico_camera.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp-mosaico-bsp
        mosaico_module_mgr
        esp_driver_cam
        espressif__esp_video
    PRIV_REQUIRES
        esp_hw_support
        esp_driver_gpio
        esp_timer
)
