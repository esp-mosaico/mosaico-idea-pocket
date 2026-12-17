# Mosaico camera

`mosaico_module_camera` manages OV3640 and SC101IOT DVP camera modules. It
discovers and claims the left slot, registers `/dev/video2`, and leaves device
opening and streaming under explicit application control:

```c
mosaico_camera_handle_t camera;
ESP_ERROR_CHECK(mosaico_camera_new(NULL, &camera));
ESP_ERROR_CHECK(mosaico_camera_open(camera));
ESP_ERROR_CHECK(mosaico_camera_start_stream(camera));

mosaico_camera_frame_t frame;
ESP_ERROR_CHECK(mosaico_camera_get_frame(camera, &frame));
/* Consume frame.data before returning it. */
ESP_ERROR_CHECK(mosaico_camera_return_frame(camera, &frame));

ESP_ERROR_CHECK(mosaico_camera_stop_stream(camera));
ESP_ERROR_CHECK(mosaico_camera_close(camera));
ESP_ERROR_CHECK(mosaico_camera_del(camera));
```

By default, the camera uses the sensor's Kconfig-selected resolution in UYVY
format with two buffers. A frame remains owned by the caller until
`mosaico_camera_return_frame()` is called. Return all frames before calling
`mosaico_camera_stop_stream()`, `mosaico_camera_close()`,
`mosaico_camera_restart()`, or `mosaico_camera_del()`. Closing capture keeps
`/dev/video2` registered so another consumer can open it.

The module controls CAM_PWDN (GPIO48 on the left slot): low = normal, high = sleep.
Opening or starting capture wakes the sensor. Successful initialization, stop,
close, and deletion leave it asleep.

Software reset may leave camera or display DMA active, causing capture failures
after reboot. Before `esp_restart()`, the application must stop requesting frames,
wait for PPA/LCD completion, return borrowed frames, and stop or delete the camera.
A DMA timeout does not cancel the transfer; do not return frames still in use.

OV3640-only tuning and flash exposure register operations are skipped for
SC101IOT. The current camera wiring supports the left slot only.

## ESP-IDF compatibility

Project-private ESP32-S31 DVP, video, sensor, I2C, and soft-reset patches are
applied into the build directory by `tools/cmake/build_patches.cmake`
without modifying the shared ESP-IDF or `managed_components` trees.
