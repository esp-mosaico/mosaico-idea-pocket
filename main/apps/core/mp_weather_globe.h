// SPDX-License-Identifier: Apache-2.0
/**
 * 3D Weather Earth exact orthographic projection, inverse screen-to-latlon
 * picking, offline place-name resolution, and coordinate formatting helpers.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Project geodetic (lat_deg, lon_deg) into camera view space (vx, vy, vz)
 * for an orthographic globe centered at (cam_lat_rad, cam_lon_rad).
 * Screen coordinates are: sx = cx + vx * radius, sy = cy - vy * radius.
 * Visible front hemisphere satisfies vz > 0.
 */
void mp_we_project_latlon(float lat_deg, float lon_deg,
                          float cam_lon_rad, float cam_lat_rad,
                          float *vx, float *vy, float *vz);

/**
 * Exact inverse of mp_we_project_latlon() + screen mapping.
 * Returns false when radius <= 1.0f or (sx, sy) falls outside the unit sphere
 * projection (r^2 > 1.0f). Outputs lat_deg in [-90, 90], lon_deg in [-180, 180].
 */
bool mp_we_unproject_screen(float sx, float sy,
                            float cx, float cy, float radius,
                            float cam_lon_rad, float cam_lat_rad,
                            float *out_lat_deg, float *out_lon_deg);

/**
 * Resolve a concise bilingual place label for any Earth coordinate without network.
 * surface_kind matches MP_EARTH_KIND_OCEAN (0), MP_EARTH_KIND_LAND (1),
 * MP_EARTH_KIND_ICE (2); pass 0xFFu when unknown.
 *  - < 120 km from a known city: direct city name
 *  - < 450 km from a known city: "近XX" (zh) / "Near XX" (en)
 *  - otherwise: ocean / polar / continent fallback guided by surface_kind
 */
void mp_we_resolve_place_label(float lat_deg, float lon_deg,
                               uint8_t surface_kind, bool en,
                               char *out, size_t cap);

/**
 * Format coordinates cleanly as e.g. "31.2°N 121.5°E".
 */
void mp_we_format_coords(float lat_deg, float lon_deg, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
