# mp_vision_cam

Pure-C, allocation-free camera preview and sensor activity helpers for Mosaico Pocket:

- `factory_camera_preview.h` / `factory_camera_preview.c`: Cache-tiled clockwise-270-degree center-cropped UYVY422-to-RGB565 conversion (`factory_camera_preview_convert()`).
- `factory_activity.h` / `factory_activity.c`: Allocation-free debounced key and dual-magnetometer differential baseline/event filter (`factory_activity_init()`, `factory_activity_keys()`, `factory_activity_magnetic()`, `factory_activity_state()`).
- `factory_camera_facing.h`: Inline front/rear flip-hinge orientation and preview mirror helpers (`factory_camera_facing()`, `factory_camera_preview_flip()`).
