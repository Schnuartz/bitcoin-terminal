#ifndef BT_CALENDAR_H
#define BT_CALENDAR_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t month;      /* 1..12 */
    uint8_t day;        /* 1..31 */
    uint16_t year;      /* original year */
    const char *title_de;
    const char *title_en;
} bt_calendar_event_t;

/** Number of built-in historical Bitcoin dates. */
size_t bt_calendar_count(void);

/** Get event by index. Returns NULL if out of bounds. */
const bt_calendar_event_t *bt_calendar_get(size_t index);

/** Find an event matching (month, day). Returns NULL if none. */
const bt_calendar_event_t *bt_calendar_find_date(int month, int day);

/** Find the next upcoming event relative to (month, day). Always returns valid entry. */
const bt_calendar_event_t *bt_calendar_next_event(int month, int day, int *days_until);

/** Format a short anniversary badge string (e.g. "17 Jahre · Genesis Block"). */
void bt_calendar_format(const bt_calendar_event_t *ev, int current_year, bool english, char *out, size_t out_len);

#ifdef __cplusplus
}
#endif

#endif /* BT_CALENDAR_H */
