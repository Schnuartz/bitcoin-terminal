#ifndef BT_UI_WORLD_DATA_H
#define BT_UI_WORLD_DATA_H

#include "bt_types.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_MAP_COLS 72
#define BT_MAP_ROWS 32

/** Row bitmask strings (72 cols x 32 rows equirectangular dot-matrix continents). */
extern const char *BT_WORLD_MAP_ROWS[BT_MAP_ROWS];

/** Built-in selectable world cities for the interactive map picker. */
size_t bt_world_cities_count(void);
const bt_city_cfg_t *bt_world_city_get(size_t idx);

/** Convert lat/lon (-90..90, -180..180) to normalized 0..1 map coordinates. */
void bt_world_latlon_to_xy(float lat, float lon, float *nx, float *ny);

#ifdef __cplusplus
}
#endif

#endif /* BT_UI_WORLD_DATA_H */
