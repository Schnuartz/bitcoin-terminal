#ifndef BT_WEBUI_H
#define BT_WEBUI_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Start embedded dark-HUD config web server & mDNS (`bitcoin-terminal.local`). */
bool bt_webui_start(void);

/** Stop web server & mDNS. */
void bt_webui_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* BT_WEBUI_H */
