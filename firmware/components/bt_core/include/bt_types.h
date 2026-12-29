#ifndef BT_TYPES_H
#define BT_TYPES_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_FW_VERSION        "1.4.0"
#define BT_PRODUCT_NAME      "Bitcoin Terminal"
#define BT_HOSTNAME          "bitcoin-terminal"
#define BT_SOFTAP_SSID       "Bitcoin-Terminal-Setup"
#define BT_DEFAULT_MEMPOOL   "https://mempool.space"
#define BT_OTA_REPO_API      "https://api.github.com/repos/schnuartz-ai/Bitcoin-Terminal/releases/latest"

#define BT_MAX_MINERS        3
#define BT_MAX_WORLD_CITIES  4
#define BT_CHART_MAX_POINTS  96
#define BT_MEMPOOL_MAX_PROJ  6
#define BT_MEMPOOL_MAX_MINED 6
#define BT_HASHRATE_MAX_PTS  48
#define BT_POOL_MAX_ITEMS    6
#define BT_WIFI_SCAN_MAX     16

typedef enum {
    BT_CUR_EUR = 0,
    BT_CUR_USD = 1,
    BT_CUR_CHF = 2,
    BT_CUR_COUNT
} bt_currency_t;

typedef enum {
    BT_PAGE_PRICE = 0,
    BT_PAGE_CHART = 1,
    BT_PAGE_MEMPOOL = 2,
    BT_PAGE_MINING = 3,
    BT_PAGE_MARKET = 4,
    BT_PAGE_BITAXE = 5,
    BT_PAGE_CALC = 6,
    BT_PAGE_CLOCK = 7,
    BT_PAGE_CONFIG = 8,
    BT_PAGE_SLIDESHOW = 9,
    BT_PAGE_COUNT = 10
} bt_page_id_t;

typedef enum {
    BT_TF_24H = 0,
    BT_TF_3D  = 1,
    BT_TF_5D  = 2,
    BT_TF_1W  = 3,
    BT_TF_1M  = 4,
    BT_TF_1Y  = 5,
    BT_TF_LIVE = 6,
    BT_TF_COUNT
} bt_timeframe_t;

typedef enum {
    BT_SOUND_NONE = 0,
    BT_SOUND_NEW_BLOCK,
    BT_SOUND_PRICE_ALERT_UP,
    BT_SOUND_PRICE_ALERT_DOWN,
    BT_SOUND_BITAXE_WARN,
    BT_SOUND_TOUCH_CLICK,
    BT_SOUND_COUNT
} bt_sound_id_t;

typedef enum {
    BT_POWER_ACTIVE = 0,
    BT_POWER_DIMMED = 1,
    BT_POWER_SLEEP  = 2
} bt_power_state_t;

typedef struct {
    char name[32];
    char tz_posix[48];
    float lat;
    float lon;
    int16_t utc_offset_min; /* fallback offset when offline/host */
} bt_city_cfg_t;

typedef struct {
    char label[24];
    char host[64];          /* IP or hostname, empty = disabled */
} bt_miner_cfg_t;

typedef enum {
    BT_NODE_PUBLIC = 0,
    BT_NODE_MEMPOOL_LOCAL = 1,
    BT_NODE_BITCOIN_RPC = 2
} bt_node_mode_t;

typedef struct {
    /* Display & UI */
    bt_currency_t currency;
    bool split_screen;
    bt_currency_t secondary_currency;
    uint16_t page_visible_mask;              /* bit per bt_page_id_t */
    uint8_t page_order[BT_PAGE_COUNT];       /* permutation of 0..9 */
    bt_timeframe_t chart_timeframe;
    uint16_t auto_rotate_sec;                /* 0, 15, 30, 60, 300 */
    uint8_t brightness;                      /* 5..100 */
    bool rotate_180;
    bool block_classic_mode;                 /* true = classic big block, false = mempool strip */
    bool clock_world_mode;                   /* true = world clock 2x2, false = single big clock */
    char language[4];                        /* "de" or "en" */

    /* Nightmode */
    bool nightmode_enabled;
    uint8_t night_start_hour;
    uint8_t night_start_min;
    uint8_t night_end_hour;
    uint8_t night_end_min;
    uint8_t night_dim_percent;               /* 0 = screen off, 1..50 = dim */

    /* Price alerts */
    bool alert_enabled;
    double alert_high;                       /* in primary currency */
    double alert_low;                        /* in primary currency */
    uint16_t alert_cooldown_sec;

    /* Network / Node */
    uint8_t node_mode;                       /* bt_node_mode_t */
    char mempool_url[128];
    char node_rpc_url[128];                  /* e.g. http://192.168.1.50:8332 */
    char node_rpc_user[48];
    char node_rpc_pass[64];
    bool node_fallback_public;               /* fallback to mempool.space if unreachable */
    char tz_posix[48];
    char wifi_ssid[33];
    char wifi_pass[65];

    /* Miners & Clocks */
    bt_miner_cfg_t miners[BT_MAX_MINERS];
    bt_city_cfg_t cities[BT_MAX_WORLD_CITIES];

    /* Sound */
    bool sound_master;
    uint8_t sound_volume;                    /* 0..100 */
    bool sound_new_block;
    bool sound_price_alert;
    bool sound_bitaxe_warn;
    bool sound_touch_click;
    bool sound_mute_night;

    /* Battery / Power Save */
    bool battery_mode;
    uint16_t auto_dim_sec;
    uint16_t auto_sleep_sec;
    uint8_t polling_multiplier;              /* 1..10x slower on battery */

    /* Calculator */
    int64_t saved_sats;

    /* SD-Card Slideshow */
    uint16_t slideshow_interval_sec;         /* 3..3600 (default 10) */
    bool slideshow_shuffle;
} bt_settings_t;

typedef struct {
    double price[BT_CUR_COUNT];
    double change_24h_pct[BT_CUR_COUNT];
    double change_7d_pct[BT_CUR_COUNT];
    double market_cap[BT_CUR_COUNT];
    double volume_24h[BT_CUR_COUNT];
    bool valid;
    int64_t updated_epoch;
} bt_price_data_t;

typedef struct {
    bt_timeframe_t timeframe;
    bt_currency_t currency;
    uint16_t count;
    float prices[BT_CHART_MAX_POINTS];
    int64_t timestamps[BT_CHART_MAX_POINTS];
    float min_price;
    float max_price;
    float delta_pct;
    bool valid;
} bt_chart_data_t;

typedef struct {
    uint32_t height;
    char pool[28];
    uint16_t tx_count;
    float total_fee_btc;
    float median_fee_sat_vb;
    float fee_min_sat_vb;
    float fee_max_sat_vb;
    float size_mb;
    int64_t timestamp;
} bt_block_info_t;

typedef struct {
    float median_fee_sat_vb;
    float fee_min_sat_vb;
    float fee_max_sat_vb;
    uint32_t tx_count;
    float vsize_mb;
    float total_fee_btc;
} bt_projected_block_t;

typedef struct {
    float fastest_fee;
    float half_hour_fee;
    float hour_fee;
    float economy_fee;
    float minimum_fee;
    bool valid;
} bt_fees_t;

typedef struct {
    float progress_pct;
    float change_pct;
    float remaining_days;
    uint32_t remaining_blocks;
    float avg_block_time_min;
    bool valid;
} bt_difficulty_t;

typedef struct {
    char name[24];
    float share_pct;
    uint32_t block_count;
    uint32_t color_hex;
} bt_pool_share_t;

typedef struct {
    uint32_t tip_height;
    uint8_t mined_count;
    bt_block_info_t mined[BT_MEMPOOL_MAX_MINED];
    uint8_t proj_count;
    bt_projected_block_t projected[BT_MEMPOOL_MAX_PROJ];
    bt_fees_t fees;
    bt_difficulty_t difficulty;
    float hashrate_ehs;
    uint8_t hashrate_hist_count;
    float hashrate_hist[BT_HASHRATE_MAX_PTS];
    uint8_t pool_count;
    bt_pool_share_t pools[BT_POOL_MAX_ITEMS];
    double circulating_btc;
    uint32_t halving_blocks_left;
    float halving_progress_pct;
    float halving_days_left;
    char halving_est_date[16];
    bool valid;
    int64_t updated_epoch;
} bt_mempool_data_t;

typedef struct {
    int score;              /* 0..100 */
    char label[24];         /* Extreme Fear .. Extreme Greed */
    int yesterday;
    int last_week;
    int last_month;
    bool valid;
    int64_t updated_epoch;
} bt_fng_data_t;

typedef struct {
    bool configured;
    bool online;
    char hostname[32];
    char ip[64];
    float hashrate_ghs;     /* AxeOS reports GH/s */
    char best_diff[20];
    char best_session_diff[20];
    float network_diff_t;   /* Trillions */
    float temp_c;
    float vr_temp_c;
    float power_w;
    uint16_t fan_rpm;
    uint8_t fan_pct;
    uint32_t shares_accepted;
    uint32_t shares_rejected;
    bool overheat_warn;
} bt_bitaxe_info_t;

typedef struct {
    bool update_available;
    char latest_version[24];
    char download_url[128];
    int64_t checked_epoch;
} bt_ota_status_t;

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secure;
} bt_wifi_ap_t;

typedef enum {
    BT_WIFI_SCAN_IDLE = 0,
    BT_WIFI_SCAN_RUNNING,
    BT_WIFI_SCAN_DONE,
    BT_WIFI_SCAN_ERROR
} bt_wifi_scan_state_t;

typedef struct {
    bool active;
    bool reachable;
    char source_label[32];
    char chain[16];
    uint32_t blocks;
    uint32_t headers;
    float sync_pct;
    int32_t peers;
    uint32_t mempool_tx;
    float mempool_mb;
    char subversion[48];
    bool pruned;
} bt_own_node_data_t;

typedef struct {
    bool wifi_connected;
    bool wifi_connecting;
    bool wifi_auth_failed;
    bool ap_mode;
    bool camera_detected;
    bool sd_mounted;
    uint16_t sd_media_count;
    char ip_addr[20];
    char softap_pass[16];
    int8_t wifi_rssi;
    bt_wifi_scan_state_t scan_state;
    uint8_t scan_count;
    bt_wifi_ap_t scan_aps[BT_WIFI_SCAN_MAX];
    bool time_synced;
    int64_t now_epoch;
    bool on_battery;
    uint8_t battery_pct;    /* 0..100, 255 = unknown/USB */
    bool nightmode_active;
    bt_power_state_t power_state;
    char last_error[64];
} bt_sys_status_t;

typedef struct {
    bt_price_data_t price;
    bt_chart_data_t chart;
    bt_mempool_data_t mempool;
    bt_fng_data_t fng;
    bt_bitaxe_info_t miners[BT_MAX_MINERS];
    bt_own_node_data_t node;
    bt_ota_status_t ota;
    bt_sys_status_t sys;
    uint32_t seq;           /* incremented on every state change */
} bt_state_t;

typedef enum {
    BT_EVT_STATE_UPDATED = 0,
    BT_EVT_NEW_BLOCK,
    BT_EVT_PRICE_ALERT_HIGH,
    BT_EVT_PRICE_ALERT_LOW,
    BT_EVT_BITAXE_WARN,
    BT_EVT_SETTINGS_CHANGED,
    BT_EVT_WIFI_CHANGED,
    BT_EVT_SOUND_PLAY,
    BT_EVT_REBOOT_REQUESTED
} bt_event_type_t;

typedef struct {
    bt_event_type_t type;
    union {
        uint32_t block_height;
        double alert_price;
        uint8_t miner_index;
        bt_sound_id_t sound_id;
    } data;
} bt_event_t;

#ifdef __cplusplus
}
#endif

#endif /* BT_TYPES_H */
