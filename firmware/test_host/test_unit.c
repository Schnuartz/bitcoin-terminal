#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt_settings.h"
#include "bt_state.h"
#include "bt_calendar.h"
#include "bt_calculator.h"
#include "bt_alerts.h"
#include "bt_nightmode.h"
#include "bt_power.h"
#include "bt_sound_router.h"
#include "bt_format.h"
#include "bt_synth.h"
#include "bt_parsers.h"
#include "bt_chart_cache.h"
#include "bt_net_service.h"
#include "bt_wifi.h"
#include "bt_wifi_qr.h"
#include "bt_camera.h"
#include "bt_media.h"
#include "bt_webui_api.h"
#include <sys/stat.h>
#include <unistd.h>
#include <png.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, msg); } \
} while (0)

static void test_settings_and_order(void)
{
    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    CHECK(cfg.currency == BT_CUR_EUR, "default currency EUR");
    CHECK(cfg.brightness == 85, "default brightness 85");
    CHECK(cfg.sound_master == true, "default sound master enabled");
    CHECK(strcmp(cfg.mempool_url, "https://mempool.space") == 0, "default mempool url");

    /* Validation clamps out-of-range fields */
    cfg.brightness = 2;
    cfg.sound_volume = 180;
    cfg.polling_multiplier = 99;
    cfg.page_order[0] = 3;
    cfg.page_order[1] = 3; /* invalid duplicate */
    strcpy(cfg.mempool_url, "https://my-node.local///");
    cfg.page_visible_mask = 0; /* illegal: hide everything */
    bt_settings_validate(&cfg);
    CHECK(cfg.brightness == 5, "brightness clamped to min 5");
    CHECK(cfg.sound_volume == 100, "volume clamped to 100");
    CHECK(cfg.polling_multiplier == 10, "polling_multiplier clamped to 10");
    CHECK(strcmp(cfg.mempool_url, "https://my-node.local") == 0, "trailing slashes stripped");
    CHECK(bt_settings_is_page_visible(&cfg, BT_PAGE_CONFIG), "CONFIG always visible");
    CHECK(bt_settings_is_page_visible(&cfg, BT_PAGE_PRICE), "fallback PRICE visible");

    /* Round-trip host NVS save/load */
    cfg.currency = BT_CUR_CHF;
    cfg.saved_sats = 12345678;
    CHECK(bt_settings_save(&cfg), "save settings");
    bt_settings_t loaded;
    CHECK(bt_settings_load(&loaded), "load settings");
    CHECK(loaded.currency == BT_CUR_CHF, "loaded currency CHF");
    CHECK(loaded.saved_sats == 12345678, "loaded saved_sats");

    /* Page navigation skips hidden pages */
    bt_settings_defaults(&cfg);
    CHECK(bt_settings_toggle_page_visible(&cfg, BT_PAGE_CHART), "hide CHART");
    CHECK(bt_settings_next_page(&cfg, BT_PAGE_PRICE, 1) == BT_PAGE_MEMPOOL, "next skips hidden CHART");
    CHECK(bt_settings_next_page(&cfg, BT_PAGE_MEMPOOL, -1) == BT_PAGE_PRICE, "prev skips hidden CHART");
}

static void test_calendar(void)
{
    CHECK(bt_calendar_count() >= 20, "calendar has 20+ events");
    const bt_calendar_event_t *gen = bt_calendar_find_date(1, 3);
    CHECK(gen != NULL && gen->year == 2009, "Genesis Block Jan 3 2009");
    const bt_calendar_event_t *pizza = bt_calendar_find_date(5, 22);
    CHECK(pizza != NULL && pizza->year == 2010, "Pizza Day May 22 2010");
    const bt_calendar_event_t *wp = bt_calendar_find_date(10, 31);
    CHECK(wp != NULL && wp->year == 2008, "Whitepaper Oct 31 2008");

    char buf[64];
    bt_calendar_format(gen, 2026, false, buf, sizeof(buf));
    CHECK(strstr(buf, "17") != NULL && strstr(buf, "Genesis") != NULL, "formatted anniversary DE");

    int days = 0;
    const bt_calendar_event_t *nxt = bt_calendar_next_event(1, 1, &days);
    CHECK(nxt == gen && days == 2, "next event after Jan 1 is Genesis in 2 days");
}

static void test_calculator(void)
{
    bt_price_data_t p = { 0 };
    p.valid = true;
    p.price[BT_CUR_EUR] = 100000.0;
    p.price[BT_CUR_USD] = 110000.0;

    bt_calc_t c;
    bt_calc_init(&c, 0);
    bt_calc_press_digit(&c, '5', &p, BT_CUR_USD);
    bt_calc_press_digit(&c, '0', &p, BT_CUR_USD);
    bt_calc_press_digit(&c, '0', &p, BT_CUR_USD);
    bt_calc_press_digit(&c, '0', &p, BT_CUR_USD);
    bt_calc_press_digit(&c, '0', &p, BT_CUR_USD);
    CHECK(c.sats == 50000, "typed 50000 sats");
    CHECK(fabs(bt_calc_value_for(&c, BT_CALC_EUR, &p, BT_CUR_USD) - 50.0) < 0.01, "50k sats @ 100k EUR = 50 EUR");

    bt_calc_select_field(&c, BT_CALC_EUR, &p, BT_CUR_USD);
    bt_calc_press_clear(&c);
    bt_calc_press_digit(&c, '1', &p, BT_CUR_USD);
    bt_calc_press_digit(&c, '0', &p, BT_CUR_USD);
    bt_calc_press_digit(&c, '0', &p, BT_CUR_USD);
    CHECK(c.sats == 100000, "100 EUR @ 100k = 100,000 sats");

    bt_calc_press_backspace(&c, &p, BT_CUR_USD);
    CHECK(c.sats == 10000, "backspace -> 10 EUR = 10,000 sats");

    char sb[32];
    bt_calc_format_btc_stash(2100000, sb, sizeof(sb));
    CHECK(strcmp(sb, "0.02100000 BTC") == 0, "stash formatted exact 8 decimals");
}

static void test_alerts_hysteresis(void)
{
    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    cfg.alert_enabled = true;
    cfg.alert_high = 90000.0;
    cfg.alert_low = 80000.0;
    cfg.alert_cooldown_sec = 60;

    bt_alert_state_t st;
    bt_alert_init(&st);

    CHECK(bt_alert_evaluate(&st, &cfg, 85000.0, 1000) == BT_ALERT_NONE, "mid price no alert");
    CHECK(bt_alert_evaluate(&st, &cfg, 90500.0, 1010) == BT_ALERT_HIGH, "high alert fires");
    CHECK(bt_alert_evaluate(&st, &cfg, 90600.0, 1020) == BT_ALERT_NONE, "no spam while unarmed/cooldown");
    CHECK(bt_alert_evaluate(&st, &cfg, 89900.0, 1090) == BT_ALERT_NONE, "within hysteresis stays disarmed");
    CHECK(bt_alert_evaluate(&st, &cfg, 89000.0, 1100) == BT_ALERT_NONE, "re-arms below hysteresis");
    CHECK(bt_alert_evaluate(&st, &cfg, 90200.0, 1110) == BT_ALERT_HIGH, "re-fires after cooldown & hysteresis");
    CHECK(bt_alert_evaluate(&st, &cfg, 79500.0, 1120) == BT_ALERT_LOW, "low alert fires");
}

static void test_nightmode_and_power(void)
{
    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    cfg.nightmode_enabled = true;
    cfg.night_start_hour = 22; cfg.night_start_min = 30;
    cfg.night_end_hour = 7;    cfg.night_end_min = 0;
    cfg.night_dim_percent = 10;

    CHECK(bt_nightmode_is_active(&cfg, 22, 30) == true, "wrap start inclusive");
    CHECK(bt_nightmode_is_active(&cfg, 23, 59) == true, "late night active");
    CHECK(bt_nightmode_is_active(&cfg, 3, 15) == true, "after midnight active");
    CHECK(bt_nightmode_is_active(&cfg, 7, 0) == false, "wrap end exclusive");
    CHECK(bt_nightmode_is_active(&cfg, 14, 0) == false, "midday inactive");

    CHECK(bt_nightmode_effective_brightness(&cfg, true, BT_POWER_ACTIVE) == 10, "night dim brightness");
    cfg.night_dim_percent = 0;
    CHECK(bt_nightmode_effective_brightness(&cfg, true, BT_POWER_ACTIVE) == 0, "night screen off");

    /* Same-day window */
    cfg.night_start_hour = 13; cfg.night_start_min = 0;
    cfg.night_end_hour = 15;   cfg.night_end_min = 0;
    CHECK(bt_nightmode_is_active(&cfg, 14, 0) == true, "same-day active");
    CHECK(bt_nightmode_is_active(&cfg, 16, 0) == false, "same-day inactive");

    /* Battery power state machine */
    cfg.battery_mode = true;
    cfg.auto_dim_sec = 60;
    cfg.auto_sleep_sec = 180;
    cfg.polling_multiplier = 4;

    bt_power_mgr_t pm;
    bt_power_init(&pm, 0);
    CHECK(bt_power_tick(&pm, &cfg, false, 999) == BT_POWER_ACTIVE, "USB always active");
    CHECK(bt_power_tick(&pm, &cfg, true, 30) == BT_POWER_ACTIVE, "battery < dim active");
    CHECK(bt_power_tick(&pm, &cfg, true, 65) == BT_POWER_DIMMED, "battery >= dim dimmed");
    CHECK(bt_power_tick(&pm, &cfg, true, 200) == BT_POWER_SLEEP, "battery >= sleep asleep");
    bt_power_touch(&pm, 205);
    CHECK(pm.state == BT_POWER_ACTIVE, "touch wakes device");
    CHECK(bt_power_poll_interval(&cfg, true, 30) == 120, "battery poll interval multiplied");
    CHECK(bt_power_poll_interval(&cfg, false, 30) == 30, "USB poll interval normal");
}

static void test_sound_router_and_synth(void)
{
    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    CHECK(bt_sound_route(&cfg, false, BT_SOUND_NEW_BLOCK) == BT_SOUND_NEW_BLOCK, "block chime routed");
    CHECK(bt_sound_route(&cfg, true, BT_SOUND_NEW_BLOCK) == BT_SOUND_NONE, "muted in nightmode");
    cfg.sound_mute_night = false;
    CHECK(bt_sound_route(&cfg, true, BT_SOUND_NEW_BLOCK) == BT_SOUND_NEW_BLOCK, "allowed when night mute off");
    cfg.sound_new_block = false;
    CHECK(bt_sound_route(&cfg, false, BT_SOUND_NEW_BLOCK) == BT_SOUND_NONE, "per-event toggle respected");
    cfg.sound_master = false;
    CHECK(bt_sound_route(&cfg, false, BT_SOUND_TOUCH_CLICK) == BT_SOUND_NONE, "master mute silences all");

    /* Verify synthesized PCM waveforms are non-silent, smooth, bounded */
    int16_t pcm[BT_SYNTH_MAX_SAMPLES];
    bt_sound_id_t ids[5] = {
        BT_SOUND_NEW_BLOCK, BT_SOUND_PRICE_ALERT_UP, BT_SOUND_PRICE_ALERT_DOWN,
        BT_SOUND_BITAXE_WARN, BT_SOUND_TOUCH_CLICK
    };
    for (int i = 0; i < 5; i++) {
        size_t n = bt_synth_render(ids[i], 80, pcm, BT_SYNTH_MAX_SAMPLES);
        CHECK(n > 100, "synth produced samples");
        int max_amp = 0;
        for (size_t k = 0; k < n; k++) {
            int a = abs((int)pcm[k]);
            if (a > max_amp) max_amp = a;
        }
        CHECK(max_amp > 1000 && max_amp <= 32767, "synth amplitude warm and unclipped");
    }
    size_t zn = bt_synth_render(BT_SOUND_NEW_BLOCK, 0, pcm, BT_SYNTH_MAX_SAMPLES);
    CHECK(zn > 0 && pcm[zn / 4] == 0, "volume 0 renders silence");
}

static void test_parsers(void)
{
    bt_price_data_t pr = { 0 };
    CHECK(bt_parse_coingecko_price(
        "{\"bitcoin\":{\"eur\":89420.5,\"usd\":96850,\"chf\":83910,"
        "\"eur_24h_change\":2.84,\"eur_market_cap\":1790000000000,\"eur_24h_vol\":42000000000}}",
        &pr), "coingecko price parse");
    CHECK(fabs(pr.price[BT_CUR_EUR] - 89420.5) < 0.1, "EUR price exact");
    CHECK(fabs(pr.change_24h_pct[BT_CUR_EUR] - 2.84) < 0.01, "EUR 24h change exact");

    bt_price_data_t pr2 = { 0 };
    CHECK(bt_parse_mempool_prices("{\"time\":1798459200,\"EUR\":89100,\"USD\":96400,\"CHF\":83600}", &pr2),
          "mempool prices fallback parse");
    CHECK(fabs(pr2.price[BT_CUR_USD] - 96400.0) < 0.1, "USD fallback exact");

    bt_chart_data_t ch = { 0 };
    CHECK(bt_parse_coingecko_chart(
        "{\"prices\":[[1000000,88000],[2000000,89000],[3000000,90000],[4000000,89500]]}",
        BT_TF_24H, BT_CUR_EUR, &ch), "chart parse");
    CHECK(ch.count == 4 && fabs(ch.min_price - 88000.0f) < 1.0f, "chart min/count");

    bt_mempool_data_t mp = { 0 };
    CHECK(bt_parse_mempool_blocks(
        "[{\"height\":981992,\"tx_count\":3412,\"size\":1720000,\"timestamp\":1798459000,"
        "\"extras\":{\"medianFee\":14.2,\"totalFees\":19400000,\"pool\":{\"name\":\"Foundry USA\"},"
        "\"feeRange\":[5.1,14.2,48.0]}}]", &mp), "mempool blocks parse");
    CHECK(mp.tip_height == 981992 && strcmp(mp.mined[0].pool, "Foundry USA") == 0, "block height & pool");

    CHECK(bt_parse_mempool_projected(
        "[{\"medianFee\":12.4,\"nTx\":3180,\"blockVSize\":1000000,\"totalFees\":17500000,"
        "\"feeRange\":[9.2,48.0]}]", &mp), "projected block parse");
    CHECK(mp.proj_count == 1 && fabs(mp.projected[0].median_fee_sat_vb - 12.4f) < 0.05f, "projected fee exact");

    CHECK(bt_parse_mempool_fees(
        "{\"fastestFee\":12.4,\"halfHourFee\":8.2,\"hourFee\":5.1,\"economyFee\":2.6,\"minimumFee\":1.2}",
        &mp.fees), "decimal fees parse");
    CHECK(fabs(mp.fees.minimum_fee - 1.2f) < 0.05f, "decimal min fee preserved");

    CHECK(bt_parse_difficulty_adj(
        "{\"progressPercent\":64.2,\"difficultyChange\":3.45,\"remainingTime\":423360000,"
        "\"remainingBlocks\":722,\"timeAvg\":580200}", &mp.difficulty), "difficulty parse");
    CHECK(fabs(mp.difficulty.remaining_days - 4.9f) < 0.1f, "difficulty days");

    CHECK(bt_parse_hashrate_3m(
        "{\"currentHashrate\":8.426e20,\"hashrates\":[{\"avgHashrate\":8.0e20},{\"avgHashrate\":8.4e20}]}",
        &mp), "hashrate parse");
    CHECK(fabs(mp.hashrate_ehs - 842.6f) < 1.0f, "hashrate EH/s");

    CHECK(bt_parse_mining_pools(
        "{\"blockCount\":1000,\"pools\":[{\"name\":\"Foundry\",\"blockCount\":314},{\"name\":\"AntPool\",\"blockCount\":228}]}",
        &mp), "pools parse");
    CHECK(mp.pool_count == 3 && fabs(mp.pools[0].share_pct - 31.4f) < 0.1f, "pool share & Andere bucket");

    bt_compute_halving_stats(981992, 1798459200LL, &mp);
    CHECK(mp.halving_blocks_left == (1050000 - 981992), "halving blocks exact");
    CHECK(mp.circulating_btc > 20130000.0 && mp.circulating_btc < 20132000.0, "circulating supply exact");

    bt_fng_data_t fg = { 0 };
    CHECK(bt_parse_fear_greed(
        "{\"data\":[{\"value\":\"68\",\"value_classification\":\"Greed\"},"
        "{\"value\":\"64\",\"value_classification\":\"Greed\"}]}", &fg), "fng parse");
    CHECK(fg.score == 68 && fg.yesterday == 64, "fng today & yesterday");

    bt_bitaxe_info_t bx = { 0 };
    CHECK(bt_parse_bitaxe_info(
        "{\"hostname\":\"Bitaxe Gamma\",\"hashRate\":1245.5,\"temp\":74.2,\"vrTemp\":65.0,"
        "\"power\":17.8,\"fanrpm\":4820,\"fanspeed\":62,\"bestDiff\":\"418.6M\","
        "\"bestSessionDiff\":\"42.1M\",\"sharesAccepted\":14820,\"sharesRejected\":14}",
        "192.168.1.42", &bx), "bitaxe parse");
    CHECK(bx.overheat_warn == true, "bitaxe overheat flag triggered at 74.2C");

    bt_ota_status_t ota = { 0 };
    CHECK(bt_parse_github_release(
        "{\"tag_name\":\"v1.2.0\",\"html_url\":\"https://github.com/example\"}", "1.0.0", &ota), "ota parse");
    CHECK(ota.update_available == true, "semver v1.2.0 > 1.0.0");
    CHECK(bt_semver_compare("v1.0.0", "1.0.0") == 0, "semver equal");
    CHECK(bt_semver_compare("v0.9.9", "1.0.0") < 0, "semver older");
}

static void test_webui_json(void)
{
    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    strcpy(cfg.wifi_pass, "SuperSecretPass");
    char *json = bt_webui_config_to_json(&cfg);
    CHECK(json != NULL, "config serialized");
    CHECK(strstr(json, "SuperSecretPass") == NULL, "wifi_pass never leaked in API JSON");
    CHECK(strstr(json, "wifi_pass_set") != NULL, "wifi_pass_set flag present");
    free(json);

    const char *patch =
        "{\"currency\":\"USD\",\"split_screen\":true,\"sound_volume\":42,"
        "\"night_start\":\"23:15\",\"night_end\":\"06:45\",\"battery_mode\":true,"
        "\"miners\":[{\"host\":\"192.168.1.99\"}]}";
    CHECK(bt_webui_config_apply_json(&cfg, patch), "apply config patch");
    CHECK(cfg.currency == BT_CUR_USD, "patched currency");
    CHECK(cfg.split_screen == true, "patched split_screen");
    CHECK(cfg.sound_volume == 42, "patched volume");
    CHECK(cfg.night_start_hour == 23 && cfg.night_start_min == 15, "patched night start");
    CHECK(cfg.night_end_hour == 6 && cfg.night_end_min == 45, "patched night end");
    CHECK(strcmp(cfg.miners[0].host, "192.168.1.99") == 0, "patched miner IP");

    bt_state_t st;
    bt_state_load_demo_data(&st, &cfg);
    char *sjson = bt_webui_status_to_json(&st, &cfg);
    CHECK(sjson != NULL && strstr(sjson, "981992") != NULL, "status json contains block height");
    CHECK(strstr(sjson, "Blocktrainer") == NULL, "zero Blocktrainer branding");
    free(sjson);
}

static void test_formatters(void)
{
    char b[48];
    bt_fmt_price(89420.0, BT_CUR_EUR, false, b, sizeof(b));
    CHECK(strcmp(b, "89.420") == 0, "EUR price formatting");
    bt_fmt_price(96850.0, BT_CUR_USD, true, b, sizeof(b));
    CHECK(strcmp(b, "$96,850") == 0, "USD price formatting");
    bt_fmt_moscow_time(89420.0, BT_CUR_EUR, b, sizeof(b));
    CHECK(strcmp(b, "1.118") == 0, "Moscow time exact");
    bt_fmt_hashrate_ghs(1245.0f, b, sizeof(b));
    CHECK(strcmp(b, "1.25 TH/s") == 0 || strcmp(b, "1.24 TH/s") == 0, "TH/s format");
    bt_fmt_hashrate_ghs(682.0f, b, sizeof(b));
    CHECK(strcmp(b, "682 GH/s") == 0, "GH/s format");
    bt_fmt_tz_delta(60, 540, b, sizeof(b));
    CHECK(strcmp(b, "+8h") == 0, "Berlin->Tokyo +8h");
    CHECK(bt_tz_is_daytime(12) && !bt_tz_is_daytime(2), "day/night helper");

    /* GT911 portrait (0..479, 0..799) -> LVGL landscape (0..799, 0..479) */
    uint16_t lx = 0, ly = 0;
    /* ROTATE_90 exact inverse of display_bridge_common.c: dx = 479 - gy, dy = gx */
    bt_touch_map_coords(479, 0, false, &lx, &ly);
    CHECK(lx == 0 && ly == 0, "ROT90 top-left maps to (0,0)");
    bt_touch_map_coords(479, 799, false, &lx, &ly);
    CHECK(lx == 799 && ly == 0, "ROT90 top-right maps to (799,0)");
    bt_touch_map_coords(0, 0, false, &lx, &ly);
    CHECK(lx == 0 && ly == 479, "ROT90 bottom-left maps to (0,479)");
    bt_touch_map_coords(0, 799, false, &lx, &ly);
    CHECK(lx == 799 && ly == 479, "ROT90 bottom-right maps to (799,479)");
    bt_touch_map_coords(240, 400, false, &lx, &ly);
    CHECK(lx == 400 && ly == 239, "ROT90 center maps cleanly");
    /* ROTATE_270 exact inverse: dx = gy, dy = 799 - gx */
    bt_touch_map_coords(0, 799, true, &lx, &ly);
    CHECK(lx == 0 && ly == 0, "ROT270 top-left maps to (0,0)");
    bt_touch_map_coords(479, 0, true, &lx, &ly);
    CHECK(lx == 799 && ly == 479, "ROT270 bottom-right maps to (799,479)");
    /* Out-of-range clamp guard */
    bt_touch_map_coords(999, 999, false, &lx, &ly);
    CHECK(lx == 799 && ly == 0, "out-of-range raw coords clamped");
}

static void test_round4_hardening(void)
{
    /* H1: URL & Host validators */
    CHECK(bt_validate_url("https://mempool.space/"), "valid https url");
    CHECK(bt_validate_url("http://192.168.1.50:3006"), "valid local node url");
    CHECK(!bt_validate_url("ftp://mempool.space"), "reject ftp scheme");
    CHECK(!bt_validate_url("https://mempool.space\r\nEvil: 1"), "reject CRLF in url");
    CHECK(!bt_validate_url("https://mempool.space foo"), "reject whitespace in url");
    CHECK(!bt_validate_url("https://"), "reject empty host url");

    CHECK(bt_validate_host("192.168.1.42"), "valid IPv4 host");
    CHECK(bt_validate_host("bitaxe.local:80"), "valid hostname:port");
    CHECK(!bt_validate_host("http://192.168.1.42"), "reject scheme in host");
    CHECK(!bt_validate_host("192.168.1.42/evil"), "reject path in host");
    CHECK(!bt_validate_host("192.168.1.42\n"), "reject newline in host");

    /* M3: CRC32 + trailing slash strip + auto_sleep_sec uint16 wrap guard + SoftAP WPA2 pass */
    uint32_t c1 = bt_crc32("BitcoinTerminal", 15);
    uint32_t c2 = bt_crc32("BitcoinTerminal", 15);
    uint32_t c3 = bt_crc32("BitcoinTermina!", 15);
    CHECK(c1 != 0 && c1 == c2 && c1 != c3, "crc32 deterministic & sensitive");

    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    snprintf(cfg.mempool_url, sizeof(cfg.mempool_url), "https://mempool.space///");
    cfg.auto_dim_sec = 65500;
    cfg.auto_sleep_sec = 10;
    bt_settings_validate(&cfg);
    CHECK(strcmp(cfg.mempool_url, "https://mempool.space") == 0, "trailing slashes stripped");
    CHECK(cfg.auto_sleep_sec >= cfg.auto_dim_sec && cfg.auto_sleep_sec <= 86400, "auto_sleep_sec no uint16 wrap");

    char p1[16], p2[16];
    uint8_t mac[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60 };
    bt_softap_derive_pass(mac, p1, sizeof(p1));
    bt_softap_derive_pass(mac, p2, sizeof(p2));
    CHECK(strlen(p1) >= 8 && strcmp(p1, p2) == 0, "softap WPA2 pass >=8 chars & deterministic");

    /* M4: Calculator dot->comma normalization & overflow bound guard */
    bt_price_data_t pd = { 0 };
    pd.price[BT_CUR_EUR] = 89000.0;
    pd.price[BT_CUR_USD] = 96000.0;
    bt_calc_t calc;
    bt_calc_init(&calc, 123456789LL);
    bt_calc_select_field(&calc, BT_CALC_BTC, &pd, BT_CUR_USD);
    CHECK(strchr(calc.input, '.') == NULL, "calculator normalized '.' to ','");
    bt_calc_press_digit(&calc, ',', &pd, BT_CUR_USD);
    int commas = 0;
    for (int i = 0; calc.input[i]; i++) if (calc.input[i] == ',') commas++;
    CHECK(commas == 1, "calculator prevents duplicate comma");

    bt_calc_init(&calc, 0);
    bt_calc_select_field(&calc, BT_CALC_BTC, &pd, BT_CUR_USD);
    for (int i = 0; i < 16; i++) bt_calc_press_digit(&calc, '9', &pd, BT_CUR_USD);
    CHECK(calc.sats <= 2100000000000000LL, "calculator clamped <= 21M BTC no UB");

    /* M2: Parser NaN/Inf, Fear & Greed clamp, non-numeric feeRange */
    bt_fng_data_t fng = { 0 };
    CHECK(bt_parse_fear_greed("{\"data\":[{\"value\":\"150\",\"value_classification\":\"Extreme Greed\"}]}", &fng), "fng over-range parse");
    CHECK(fng.score == 100, "fng clamped to 100");
    CHECK(bt_parse_fear_greed("{\"data\":[{\"value\":\"-9\",\"value_classification\":\"Fear\"}]}", &fng), "fng under-range parse");
    CHECK(fng.score == 0, "fng clamped to 0");

    bt_mempool_data_t mp = { 0 };
    CHECK(bt_parse_mempool_projected(
        "[{\"medianFee\":5.5,\"nTx\":1000,\"blockVSize\":1000000,\"totalFees\":100000,"
        "\"feeRange\":[\"bad\",2.0,9.5]}]", &mp), "projected parse ok");
    CHECK(mp.proj_count == 1 && mp.projected[0].fee_min_sat_vb >= 0.0f && mp.projected[0].fee_max_sat_vb >= 9.0f,
          "feeRange ignores non-numeric");

    /* C2 & M2: WebUI saved_sats privacy + invalid page_order rejection */
    bt_settings_defaults(&cfg);
    cfg.saved_sats = 42000000LL;
    char *json = bt_webui_config_to_json(&cfg);
    CHECK(json != NULL && strstr(json, "saved_sats") == NULL, "saved_sats NOT leaked in GET /api/config");
    free(json);
    CHECK(bt_webui_config_apply_json(&cfg, "{\"saved_sats\":0,\"page_order\":[0,\"bad\",99,1,2,3,4,5,6]}"), "apply privacy+bad order");
    CHECK(cfg.saved_sats == 42000000LL, "saved_sats NOT overwritten by WebUI POST");
    CHECK(cfg.page_order[0] == 0 && cfg.page_order[1] == 1, "invalid page_order entries ignored cleanly");

    /* C4: Power touch activity atomic handshake */
    bt_power_note_activity();
    CHECK(bt_power_consume_activity() == true, "power activity consumed once");
    CHECK(bt_power_consume_activity() == false, "power activity cleared after consume");

    /* C1: Async Wi-Fi scan request state transition (host stub) */
    bt_wifi_request_scan();
    bt_state_t st;
    bt_state_get(&st);
    CHECK(st.sys.scan_state == BT_WIFI_SCAN_RUNNING, "async scan transitions to RUNNING");
    bt_wifi_service_pending();
    bt_state_get(&st);
    CHECK(st.sys.scan_state == BT_WIFI_SCAN_DONE, "async scan completes via service_pending");
}

static void test_round5_upgrades(void)
{
    /* 1. Wi-Fi QR payload parser */
    char ssid[33] = { 0 }, pass[65] = { 0 };
    bool hidden = false;

    CHECK(bt_parse_wifi_qr("WIFI:T:WPA;S:BitcoinLAN;P:Satoshi21M;;", ssid, sizeof(ssid), pass, sizeof(pass), &hidden),
          "wifi qr WPA parse");
    CHECK(strcmp(ssid, "BitcoinLAN") == 0 && strcmp(pass, "Satoshi21M") == 0 && !hidden,
          "wifi qr WPA fields exact");

    CHECK(bt_parse_wifi_qr("wifi:S:Cafe\\;Guest\\:1;P:a\\,b\\\\c;H:true;T:WPA;;", ssid, sizeof(ssid), pass, sizeof(pass), &hidden),
          "wifi qr lowercase + escaped + reordered");
    CHECK(strcmp(ssid, "Cafe;Guest:1") == 0 && strcmp(pass, "a,b\\c") == 0 && hidden,
          "wifi qr unescaped chars & hidden flag exact");

    CHECK(bt_parse_wifi_qr("WIFI:T:nopass;S:OpenNode;P:ignored;;", ssid, sizeof(ssid), pass, sizeof(pass), &hidden),
          "wifi qr nopass parse");
    CHECK(strcmp(ssid, "OpenNode") == 0 && pass[0] == '\0', "wifi qr nopass clears password");

    CHECK(!bt_parse_wifi_qr("https://bitcoin.org", ssid, sizeof(ssid), pass, sizeof(pass), &hidden),
          "wifi qr rejects non-WIFI payload");
    CHECK(!bt_parse_wifi_qr("WIFI:T:WPA;S:;P:12345678;;", ssid, sizeof(ssid), pass, sizeof(pass), &hidden),
          "wifi qr rejects empty SSID");
    CHECK(!bt_parse_wifi_qr("WIFI:T:WPA;S:ThisSSIDIsDefinitelyWayLongerThan32Characters;P:12345678;;",
                            ssid, sizeof(ssid), pass, sizeof(pass), &hidden),
          "wifi qr rejects oversized SSID (>32)");

    /* 2. Bitcoin Core JSON-RPC response parsers */
    bt_own_node_data_t nd = { 0 };
    CHECK(bt_parse_rpc_blockchain_info(
              "{\"result\":{\"chain\":\"main\",\"blocks\":981992,\"headers\":981992,"
              "\"verificationprogress\":0.9999,\"pruned\":false},\"error\":null}", &nd),
          "rpc getblockchaininfo parse");
    CHECK(nd.blocks == 981992 && nd.headers == 981992 && nd.sync_pct > 99.9f &&
          strcmp(nd.chain, "main") == 0 && !nd.pruned, "rpc blockchain fields exact");
    CHECK(!bt_parse_rpc_blockchain_info("{\"result\":null,\"error\":{\"code\":-1,\"message\":\"err\"}}", &nd),
          "rpc rejects error response");

    CHECK(bt_parse_rpc_network_info(
              "{\"result\":{\"connections\":12,\"subversion\":\"/Satoshi:28.0.0/\"},\"error\":null}", &nd),
          "rpc getnetworkinfo parse");
    CHECK(nd.peers == 12 && strcmp(nd.subversion, "/Satoshi:28.0.0/") == 0, "rpc network fields exact");

    CHECK(bt_parse_rpc_mempool_info(
              "{\"result\":{\"size\":4820,\"bytes\":18400000},\"error\":null}", &nd),
          "rpc getmempoolinfo parse");
    CHECK(nd.mempool_tx == 4820 && fabsf(nd.mempool_mb - 18.4f) < 0.05f, "rpc mempool fields exact");

    /* 3. Own-node NVS v3 settings persistence + RPC password privacy in WebUI API */
    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    cfg.node_mode = BT_NODE_BITCOIN_RPC;
    snprintf(cfg.mempool_url, sizeof(cfg.mempool_url), "http://umbrel.local:3006");
    snprintf(cfg.node_rpc_url, sizeof(cfg.node_rpc_url), "http://192.168.1.50:8332");
    snprintf(cfg.node_rpc_user, sizeof(cfg.node_rpc_user), "bitcoinrpc");
    snprintf(cfg.node_rpc_pass, sizeof(cfg.node_rpc_pass), "UltraSecretRpcPass");
    cfg.node_fallback_public = true;
    CHECK(bt_settings_save(&cfg), "save NVS v3 own-node settings");

    bt_settings_t loaded;
    CHECK(bt_settings_load(&loaded), "load NVS v3 own-node settings");
    CHECK(loaded.node_mode == BT_NODE_BITCOIN_RPC &&
          strcmp(loaded.node_rpc_url, "http://192.168.1.50:8332") == 0 &&
          strcmp(loaded.node_rpc_pass, "UltraSecretRpcPass") == 0,
          "NVS v3 own-node round-trip exact");

    char *jcfg = bt_webui_config_to_json(&loaded);
    CHECK(jcfg != NULL && strstr(jcfg, "UltraSecretRpcPass") == NULL, "node_rpc_pass NEVER leaked in GET /api/config");
    CHECK(strstr(jcfg, "node_rpc_pass_set") != NULL, "node_rpc_pass_set flag present");
    free(jcfg);

    /* Omitting node_rpc_pass preserves existing secret */
    CHECK(bt_webui_config_apply_json(&loaded, "{\"node_mode\":2,\"node_rpc_user\":\"newuser\"}"),
          "apply patch omitting node_rpc_pass");
    CHECK(strcmp(loaded.node_rpc_user, "newuser") == 0 &&
          strcmp(loaded.node_rpc_pass, "UltraSecretRpcPass") == 0,
          "node_rpc_pass preserved when omitted");

    /* 4. Camera detection state gating */
    bt_camera_set_detected_for_test(false);
    bt_state_t st;
    bt_state_get(&st);
    CHECK(!bt_camera_is_detected() && !st.sys.camera_detected, "camera absent hides QR scan");
    CHECK(!bt_camera_qr_start(NULL, NULL), "camera start refused when absent");
    bt_camera_set_detected_for_test(true);
    bt_state_get(&st);
    CHECK(bt_camera_is_detected() && st.sys.camera_detected, "camera present enables QR scan");
    bt_camera_set_detected_for_test(false);

    /* 5. Automatic SoftAP disabled on boot; manual start/stop AP works */
    CHECK(bt_wifi_init(), "bt_wifi_init succeeds");
    CHECK(!bt_wifi_is_ap_mode(), "no automatic SoftAP after bt_wifi_init");
    CHECK(bt_wifi_start_ap() && bt_wifi_is_ap_mode(), "manual SoftAP start works");
    CHECK(bt_wifi_stop_ap() && !bt_wifi_is_ap_mode(), "manual SoftAP stop works");

    /* 6. Kraken Ticker & OHLC fallbacks + mempool 7D historical % change */
    bt_price_data_t kp = { 0 };
    const char *kt = "{\"result\":{\"XXBTZEUR\":{\"c\":[\"88000.0\",\"0.1\"],\"o\":\"80000.0\"},"
                     "\"XXBTZUSD\":{\"c\":[\"96000.0\",\"0.1\"],\"o\":\"90000.0\"},"
                     "\"XBTCHF\":{\"c\":[\"82000.0\",\"0.1\"],\"o\":\"80000.0\"}}}";
    CHECK(bt_parse_kraken_ticker(kt, &kp), "kraken ticker parse");
    CHECK(fabs(kp.price[BT_CUR_EUR] - 88000.0) < 0.1 && fabs(kp.change_24h_pct[BT_CUR_EUR] - 10.0) < 0.05,
          "kraken EUR price & 24h delta exact");
    CHECK(bt_parse_mempool_hist_7d("{\"prices\":[{\"EUR\":80000,\"USD\":90000,\"CHF\":80000}]}", &kp),
          "mempool 7d historical parse");
    CHECK(fabs(kp.change_7d_pct[BT_CUR_EUR] - 10.0) < 0.05, "7d EUR delta +10.0%");

    bt_chart_data_t kc = { 0 };
    const char *ko = "{\"error\":[],\"result\":{\"XXBTZEUR\":["
                     "[1797000000,\"80000\",\"81000\",\"79500\",\"80500\",\"80200\",\"1.0\",10],"
                     "[1797003600,\"80500\",\"82000\",\"80400\",\"82000\",\"81200\",\"2.0\",20],"
                     "[1797007200,\"82000\",\"85000\",\"81800\",\"84525\",\"83500\",\"3.0\",30]]}}";
    CHECK(bt_parse_kraken_ohlc(ko, BT_TF_24H, BT_CUR_EUR, &kc), "kraken OHLC chart parse");
    CHECK(kc.count == 3 && fabs(kc.delta_pct - 5.0f) < 0.1f, "kraken OHLC points & delta exact");
}

static void write_test_bmp24(const char *path, int w, int h, uint8_t r, uint8_t g, uint8_t b)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return;
    uint32_t row_sz = (uint32_t)(((w * 3 + 3) / 4) * 4);
    uint32_t img_sz = row_sz * (uint32_t)h;
    uint32_t fsz = 54u + img_sz;
    uint8_t hdr[54] = { 0 };
    hdr[0] = 'B'; hdr[1] = 'M';
    hdr[2] = (uint8_t)fsz; hdr[3] = (uint8_t)(fsz >> 8); hdr[4] = (uint8_t)(fsz >> 16); hdr[5] = (uint8_t)(fsz >> 24);
    hdr[10] = 54;
    hdr[14] = 40;
    hdr[18] = (uint8_t)w; hdr[19] = (uint8_t)(w >> 8);
    hdr[22] = (uint8_t)h; hdr[23] = (uint8_t)(h >> 8);
    hdr[26] = 1;
    hdr[28] = 24;
    fwrite(hdr, 1, 54, fp);
    uint8_t *row = calloc(1, row_sz);
    for (int x = 0; x < w; x++) {
        row[x * 3 + 0] = b;
        row[x * 3 + 1] = g;
        row[x * 3 + 2] = r;
    }
    for (int y = 0; y < h; y++) fwrite(row, 1, row_sz, fp);
    free(row);
    fclose(fp);
}

static void write_test_png(const char *path, int w, int h, uint8_t r, uint8_t g, uint8_t b)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png_create_info_struct(png);
    png_init_io(png, fp);
    png_set_IHDR(png, info, (png_uint_32)w, (png_uint_32)h, 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    uint8_t *row = malloc((size_t)w * 3);
    for (int x = 0; x < w; x++) { row[x * 3] = r; row[x * 3 + 1] = g; row[x * 3 + 2] = b; }
    for (int y = 0; y < h; y++) png_write_row(png, row);
    free(row);
    png_write_end(png, NULL);
    png_destroy_write_struct(&png, &info);
    fclose(fp);
}

static void write_test_avi(const char *path)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return;
    /* Minimal valid RIFF/AVI with hdrl/avih (100000 us = 10 fps -> 100ms) + movi/00dc JPEG stub */
    const uint8_t jpg[6] = { 0xFF, 0xD8, 0x00, 0x01, 0xFF, 0xD9 };
    uint8_t avih[56] = { 0 };
    uint32_t us = 100000u; /* 10 fps -> 100 ms */
    avih[0] = (uint8_t)us; avih[1] = (uint8_t)(us >> 8); avih[2] = (uint8_t)(us >> 16); avih[3] = (uint8_t)(us >> 24);
    uint32_t hdrl_sz = 4 + 8 + 56;
    uint32_t movi_sz = 4 + 8 + 6;
    uint32_t riff_sz = 4 + 8 + hdrl_sz + 8 + movi_sz;

    uint8_t le[4];
    #define WR_U32(v) do { le[0]=(uint8_t)(v); le[1]=(uint8_t)((v)>>8); le[2]=(uint8_t)((v)>>16); le[3]=(uint8_t)((v)>>24); fwrite(le,1,4,fp); } while(0)
    fwrite("RIFF", 1, 4, fp); WR_U32(riff_sz); fwrite("AVI ", 1, 4, fp);
    fwrite("LIST", 1, 4, fp); WR_U32(hdrl_sz); fwrite("hdrl", 1, 4, fp);
    fwrite("avih", 1, 4, fp); WR_U32(56); fwrite(avih, 1, 56, fp);
    fwrite("LIST", 1, 4, fp); WR_U32(movi_sz); fwrite("movi", 1, 4, fp);
    fwrite("00dc", 1, 4, fp); WR_U32(6); fwrite(jpg, 1, 6, fp);
    #undef WR_U32
    fclose(fp);
}

static void test_v130_slideshow_and_migration(void)
{
    /* 1. Version bump & NVS v3 -> v4 lossless migration */
    CHECK(strcmp(BT_FW_VERSION, "1.4.0") == 0, "BT_FW_VERSION is 1.4.0");
    CHECK(BT_PAGE_SLIDESHOW == 9 && BT_PAGE_COUNT == 10, "BT_PAGE_SLIDESHOW=9 BT_PAGE_COUNT=10");

    bt_settings_t src;
    bt_settings_defaults(&src);
    src.currency = BT_CUR_USD;
    src.node_mode = BT_NODE_BITCOIN_RPC;
    snprintf(src.wifi_ssid, sizeof(src.wifi_ssid), "SatoshiWiFi");
    snprintf(src.wifi_pass, sizeof(src.wifi_pass), "21MillionForever!");
    snprintf(src.mempool_url, sizeof(src.mempool_url), "http://umbrel.local:3006");
    src.saved_sats = 21000000LL;
    src.sound_volume = 55;

    uint8_t v3buf[sizeof(bt_settings_t) + 64];
    size_t v3len = bt_settings_test_make_v3_blob(&src, v3buf, sizeof(v3buf));
    CHECK(v3len > 0, "frozen v3 blob built");

    bt_settings_t migrated;
    CHECK(bt_settings_migrate_v3_blob(v3buf, v3len, &migrated), "v3 -> v4 migration ok");
    CHECK(strcmp(migrated.wifi_ssid, "SatoshiWiFi") == 0 &&
          strcmp(migrated.wifi_pass, "21MillionForever!") == 0, "Wi-Fi credentials preserved across v3->v4");
    CHECK(migrated.currency == BT_CUR_USD && migrated.node_mode == BT_NODE_BITCOIN_RPC &&
          strcmp(migrated.mempool_url, "http://umbrel.local:3006") == 0, "node & currency preserved");
    CHECK(migrated.saved_sats == 21000000LL && migrated.sound_volume == 55, "sats & volume preserved");
    CHECK(migrated.page_order[9] == BT_PAGE_SLIDESHOW &&
          bt_settings_is_page_visible(&migrated, BT_PAGE_SLIDESHOW), "DIASHOW appended & visible");
    CHECK(migrated.slideshow_interval_sec == 10 && !migrated.slideshow_shuffle, "slideshow defaults set");

    /* Corrupt CRC rejected */
    v3buf[v3len - 1] ^= 0xFF;
    CHECK(!bt_settings_migrate_v3_blob(v3buf, v3len, &migrated), "corrupt v3 blob rejected");

    /* 2. Slideshow settings validation & WebUI JSON round-trip (10-element page_order) */
    bt_settings_t cfg;
    bt_settings_defaults(&cfg);
    cfg.slideshow_interval_sec = 1;
    bt_settings_validate(&cfg);
    CHECK(cfg.slideshow_interval_sec == 3, "slideshow interval clamped to min 3s");
    cfg.slideshow_interval_sec = 9999;
    bt_settings_validate(&cfg);
    CHECK(cfg.slideshow_interval_sec == 3600, "slideshow interval clamped to max 3600s");

    char *jcfg = bt_webui_config_to_json(&cfg);
    CHECK(jcfg != NULL && strstr(jcfg, "slideshow_interval_sec") != NULL &&
          strstr(jcfg, "slideshow_shuffle") != NULL, "WebUI config JSON includes slideshow keys");
    free(jcfg);
    CHECK(bt_webui_config_apply_json(&cfg,
              "{\"slideshow_interval_sec\":30,\"slideshow_shuffle\":true,\"page_order\":[0,1,2,3,4,5,6,7,9,8]}"),
          "WebUI config patch 10-element page_order");
    CHECK(cfg.slideshow_interval_sec == 30 && cfg.slideshow_shuffle &&
          cfg.page_order[8] == BT_PAGE_SLIDESHOW && cfg.page_order[9] == BT_PAGE_CONFIG,
          "WebUI 10-element page_order & slideshow fields applied");

    /* 3. bt_media directory scan + extension filter + sorting + BMP/PNG/MJPEG/AVI decoders */
    const char *root = "/tmp/bt_unit_sd";
    mkdir(root, 0755);
    mkdir("/tmp/bt_unit_sd/photos", 0755);
    write_test_bmp24("/tmp/bt_unit_sd/b_amber.bmp", 64, 48, 247, 147, 26);
    write_test_png("/tmp/bt_unit_sd/photos/a_green.png", 64, 48, 34, 197, 94);
    write_test_avi("/tmp/bt_unit_sd/c_clip.avi");
    {
        FILE *fm = fopen("/tmp/bt_unit_sd/d_loop.mjpeg", "wb");
        const uint8_t f1[6] = { 0xFF, 0xD8, 0x11, 0x22, 0xFF, 0xD9 };
        const uint8_t f2[6] = { 0xFF, 0xD8, 0x33, 0x44, 0xFF, 0xD9 };
        if (fm) { fwrite(f1, 1, 6, fm); fwrite(f2, 1, 6, fm); fclose(fm); }
        FILE *fi = fopen("/tmp/bt_unit_sd/._ignored.jpg", "wb");
        if (fi) { fputs("junk", fi); fclose(fi); }
        FILE *fd = fopen("/tmp/bt_unit_sd/.DS_Store", "wb");
        if (fd) { fputs("junk", fd); fclose(fd); }
    }

    bt_media_set_root_dir(root);
    CHECK(bt_media_mount(), "host bt_media_mount ok");
    CHECK(bt_media_count() == 4, "media scan found 4 valid files (ignored ._ & .DS_Store)");
    const bt_media_entry_t *e0 = bt_media_get(0);
    const bt_media_entry_t *e1 = bt_media_get(1);
    const bt_media_entry_t *e2 = bt_media_get(2);
    const bt_media_entry_t *e3 = bt_media_get(3);
    CHECK(e0 && e0->type == BT_MEDIA_BMP && strcmp(e0->name, "b_amber.bmp") == 0, "entry 0 sorted BMP");
    CHECK(e1 && e1->type == BT_MEDIA_AVI && strcmp(e1->name, "c_clip.avi") == 0, "entry 1 sorted AVI");
    CHECK(e2 && e2->type == BT_MEDIA_MJPEG && strcmp(e2->name, "d_loop.mjpeg") == 0, "entry 2 sorted MJPEG");
    CHECK(e3 && e3->type == BT_MEDIA_PNG && strcmp(e3->name, "a_green.png") == 0, "entry 3 sorted subdir PNG");

    bt_state_t st;
    bt_state_get(&st);
    CHECK(st.sys.sd_mounted && st.sys.sd_media_count == 4, "bt_state.sys SD counters updated");

    /* Real 24-bit BMP decode into 800x480 RGB565 */
    uint16_t *fb = calloc(800u * 480u, sizeof(uint16_t));
    CHECK(fb != NULL && bt_media_decode_photo(e0->path, fb, 800, 480), "BMP decode ok");
    uint16_t center_bmp = fb[240 * 800 + 400];
    CHECK(center_bmp != 0 && ((center_bmp >> 11) > 25), "BMP center pixel is Bitcoin amber");

    /* Real PNG decode via libpng into 800x480 RGB565 */
    CHECK(fb != NULL && bt_media_decode_photo(e3->path, fb, 800, 480), "PNG decode via libpng ok");
    uint16_t center_png = fb[240 * 800 + 400];
    CHECK(center_png != 0 && (((center_png >> 5) & 0x3F) > 40), "PNG center pixel is green");

    /* Real AVI header/avih + 00dc frame streaming */
    CHECK(bt_media_video_open(e1->path), "AVI open ok");
    CHECK(bt_media_video_frame_delay_ms() == 100, "AVI avih delay parsed as 100ms (10 fps)");
    bool eof = false;
    CHECK(bt_media_video_next_frame(fb, 800, 480, &eof) == 100 && !eof, "AVI frame 1 read");
    bt_media_video_next_frame(fb, 800, 480, &eof);
    CHECK(eof, "AVI reaches EOF cleanly");
    bt_media_video_close();

    /* Real MJPEG multi-frame stream */
    CHECK(bt_media_video_open(e2->path), "MJPEG open ok");
    eof = false;
    CHECK(bt_media_video_next_frame(fb, 800, 480, &eof) > 0 && !eof, "MJPEG frame 1");
    CHECK(bt_media_video_next_frame(fb, 800, 480, &eof) > 0 && !eof, "MJPEG frame 2");
    bt_media_video_next_frame(fb, 800, 480, &eof);
    CHECK(eof, "MJPEG reaches EOF cleanly");
    bt_media_video_close();
    bt_media_unmount();
    free(fb);
}

static void test_v140_fast_chart_engine(void)
{
    /* 1. Streaming parsers: malformed, truncated, NaN, negative, reordered keys, edge safety */
    bt_chart_data_t ch = { 0 };
    bt_raw_candle_t raw[BT_CHART_RAW_MAX];
    bt_price_data_t pr = { 0 };

    CHECK(!bt_parse_kraken_ohlc("", BT_TF_24H, BT_CUR_EUR, &ch), "kraken ohlc rejects empty");
    CHECK(!bt_parse_kraken_ohlc("{\"result\":{\"XXBTZEUR\":[[1797000000,\"80000\"", BT_TF_24H, BT_CUR_EUR, &ch),
          "kraken ohlc rejects truncated array");
    CHECK(!bt_parse_kraken_ohlc("{\"error\":[\"EQuery:Unknown\"],\"result\":{}}", BT_TF_24H, BT_CUR_EUR, &ch),
          "kraken ohlc rejects empty result");
    CHECK(!bt_parse_kraken_ohlc("{\"result\":{\"XXBTZEUR\":[[1797000000,\"80000\",\"81000\",\"79500\",\"NaN\"],"
                                "[1797003600,\"80000\",\"81000\",\"79500\",\"-100\"]]}}",
                                BT_TF_24H, BT_CUR_EUR, &ch), "kraken ohlc rejects NaN & negative close");
    CHECK(!bt_parse_kraken_ohlc("{\"result\":{\"XXBTZEUR\":[[1797000000,\"80000\",\"81000\",\"79500\",\"80500\"]]}}",
                                BT_TF_24H, BT_CUR_EUR, &ch), "kraken ohlc rejects single candle");
    CHECK(bt_parse_kraken_ohlc_raw("{\"result\":{\"last\":1797007200,\"XXBTZEUR\":["
                                   "[1797000000,\"80000\",\"81000\",\"79500\",\"80500.25\",\"80200\",\"1.0\",10],"
                                   "[1797003600,\"80500\",\"82000\",\"80400\",82000.75,\"81200\",\"2.0\",20]]}}",
                                   raw, BT_CHART_RAW_MAX) == 2,
          "kraken ohlc raw skips non-array 'last' key & handles quoted+numeric close");
    CHECK(raw[0].ts == 1797000000u && fabsf(raw[0].price - 80500.25f) < 0.05f &&
          raw[1].ts == 1797003600u && fabsf(raw[1].price - 82000.75f) < 0.05f,
          "kraken ohlc raw values exact");

    CHECK(!bt_parse_coingecko_chart("{\"prices\":[[1000000,88000]", BT_TF_24H, BT_CUR_EUR, &ch),
          "coingecko chart rejects truncated JSON");
    CHECK(!bt_parse_coingecko_chart("{\"prices\":[[1000000,\"NaN\"],[2000000,-50]]}",
                                    BT_TF_24H, BT_CUR_EUR, &ch),
          "coingecko chart rejects NaN/negative");
    CHECK(bt_parse_coingecko_chart_raw(
              "{\"prices\":[[1797000000000,88000.5],[1797003600000,89100.25],[1797007200000,90200.0]],"
              "\"market_caps\":[[1797000000000,1.7e12]]}", raw, BT_CHART_RAW_MAX) == 3,
          "coingecko raw parses 3 pts & stops before market_caps");
    CHECK(raw[0].ts == 1797000000u && fabsf(raw[2].price - 90200.0f) < 0.05f, "coingecko raw values exact");

    /* Kraken ticker: reordered keys ("o" before "c"), alternate pair names, scientific notation, invalid rejected */
    memset(&pr, 0, sizeof(pr));
    CHECK(bt_parse_kraken_ticker(
              "{\"error\":[],\"result\":{\"XBTEUR\":{\"o\":\"80000.0\",\"a\":[\"88010\",\"1\"],\"c\":[\"88000.5\",\"0.2\"]},"
              "\"XBTUSD\":{\"o\":90000,\"c\":[99000.0,\"0.1\"]},\"XXBTZCHF\":{\"o\":\"80000\",\"c\":[\"84000\",\"0.1\"]}}}",
              &pr), "kraken ticker reordered keys & alt pair names");
    CHECK(fabs(pr.price[BT_CUR_EUR] - 88000.5) < 0.01 && fabs(pr.change_24h_pct[BT_CUR_EUR] - 10.0006) < 0.01 &&
          fabs(pr.price[BT_CUR_USD] - 99000.0) < 0.01 && fabs(pr.change_24h_pct[BT_CUR_USD] - 10.0) < 0.01 &&
          fabs(pr.price[BT_CUR_CHF] - 84000.0) < 0.01 && fabs(pr.change_24h_pct[BT_CUR_CHF] - 5.0) < 0.01,
          "kraken ticker all 3 currencies & 24h delta exact");
    CHECK(!bt_parse_kraken_ticker("{\"error\":[\"EGeneral\"],\"result\":{\"XXBTZEUR\":{\"c\":[\"NaN\",\"0\"]}}}", &pr),
          "kraken ticker rejects NaN price");
    CHECK(!bt_parse_kraken_ticker("{\"result\":{\"XXBTZEUR\":{\"c\":[\"50.0\",\"1\"]}}}", &pr),
          "kraken ticker rejects sub-100 bogus price");

    /* 2. Multi-resolution candle slicing (15m->Live/24H/3D/5D/1W, 240m->1M, 1440m->1Y) */
    bt_chart_cache_clear_all();
    const int64_t now_ep = 1798459200LL;
    bt_raw_candle_t r_short[720], r_med[720], r_long[720];
    for (int i = 0; i < 720; i++) {
        r_short[i].ts = (uint32_t)(now_ep - (int64_t)(719 - i) * 900LL);
        r_short[i].price = 80000.0f + (float)i * 12.5f; /* 80000 .. 88987.5 */
        r_med[i].ts   = (uint32_t)(now_ep - (int64_t)(719 - i) * 14400LL);
        r_med[i].price = 70000.0f + (float)i * 25.0f;
        r_long[i].ts  = (uint32_t)(now_ep - (int64_t)(719 - i) * 86400LL);
        r_long[i].price = 45000.0f + (float)i * 60.0f;
    }

    bt_chart_cache_put_raw(BT_CUR_EUR, BT_CHART_SPAN_SHORT, r_short, 720, now_ep);

    /* Short span alone MUST instantly satisfy Live, 24H, 3D, 5D, 1W */
    bt_timeframe_t short_tfs[5] = { BT_TF_LIVE, BT_TF_24H, BT_TF_3D, BT_TF_5D, BT_TF_1W };
    for (int k = 0; k < 5; k++) {
        memset(&ch, 0, sizeof(ch));
        CHECK(bt_chart_cache_get(BT_CUR_EUR, short_tfs[k], 0.0, now_ep, &ch), "short bundle slices short TFs");
        int64_t actual_span = ch.timestamps[ch.count - 1] - ch.timestamps[0];
        int64_t expected_win = bt_chart_window_sec(short_tfs[k]);
        CHECK(ch.timeframe == short_tfs[k] && ch.currency == BT_CUR_EUR && ch.count >= 24 &&
              actual_span >= (expected_win - 900) && actual_span <= (expected_win + 900),
              "sliced window duration matches timeframe exactly");
    }

    /* 1M and 1Y are cold misses before MEDIUM/LONG arrive; USD is strictly isolated from EUR */
    CHECK(!bt_chart_cache_get(BT_CUR_EUR, BT_TF_1M, 0.0, now_ep, &ch), "1M cold miss before MEDIUM/LONG");
    CHECK(!bt_chart_cache_get(BT_CUR_EUR, BT_TF_1Y, 0.0, now_ep, &ch), "1Y cold miss before LONG");
    CHECK(!bt_chart_cache_get(BT_CUR_USD, BT_TF_24H, 0.0, now_ep, &ch), "USD strictly isolated from EUR");

    /* LONG span provides 1Y AND acts as instant fallback for 1M (while marking 1M not-yet-fresh!) */
    bt_chart_cache_put_raw(BT_CUR_EUR, BT_CHART_SPAN_LONG, r_long, 720, now_ep);
    CHECK(bt_chart_cache_get(BT_CUR_EUR, BT_TF_1Y, 0.0, now_ep, &ch) && ch.count == BT_CHART_MAX_POINTS,
          "LONG bundle slices 1Y to 96 pts");
    CHECK(bt_chart_cache_is_fresh(BT_CUR_EUR, BT_TF_1Y, now_ep + 300, 1), "1Y fresh within 600s TTL");
    CHECK(!bt_chart_cache_is_fresh(BT_CUR_EUR, BT_TF_1Y, now_ep + 605, 1), "1Y expired after 600s TTL");
    CHECK(bt_chart_cache_is_fresh(BT_CUR_EUR, BT_TF_1Y, now_ep + 605, 2), "1Y respects battery ttl_mult=2");
    CHECK(bt_chart_cache_get(BT_CUR_EUR, BT_TF_1M, 0.0, now_ep, &ch) && ch.count >= 30,
          "1M gets instant fallback from LONG");
    CHECK(!bt_chart_cache_is_fresh(BT_CUR_EUR, BT_TF_1M, now_ep, 1),
          "1M fallback reports not-fresh so MEDIUM upgrades in background");

    /* MEDIUM span upgrades 1M to full 96-pt resolution and marks it fresh */
    bt_chart_cache_put_raw(BT_CUR_EUR, BT_CHART_SPAN_MEDIUM, r_med, 720, now_ep);
    CHECK(bt_chart_cache_get(BT_CUR_EUR, BT_TF_1M, 0.0, now_ep, &ch) && ch.count == BT_CHART_MAX_POINTS,
          "MEDIUM upgrades 1M to 96 pts");
    CHECK(bt_chart_cache_is_fresh(BT_CUR_EUR, BT_TF_1M, now_ep + 10, 1), "1M fresh after MEDIUM ingest");

    /* 3. Live spot price anchoring & exact delta_pct / min / max recomputation */
    CHECK(bt_chart_cache_get(BT_CUR_EUR, BT_TF_LIVE, 92000.0, now_ep + 120, &ch), "Live slice with spot anchor");
    CHECK(fabsf(ch.prices[ch.count - 1] - 92000.0f) < 0.5f, "anchor appended/updated tail to exact live spot");
    CHECK(ch.timestamps[ch.count - 1] == now_ep + 120, "anchor updated tail timestamp");
    CHECK(fabsf(ch.max_price - 92000.0f) < 0.5f, "anchor recomputed max_price");
    float expected_delta = ((92000.0f - ch.prices[0]) / ch.prices[0]) * 100.0f;
    CHECK(fabsf(ch.delta_pct - expected_delta) < 0.02f, "anchor recomputed exact delta_pct");

    /* Anchor breaking BELOW min_price recomputes min_price & negative delta_pct */
    bt_chart_anchor_live_price(&ch, 75000.0, now_ep + 130);
    CHECK(fabsf(ch.min_price - 75000.0f) < 0.5f && ch.delta_pct < 0.0f,
          "anchor breaking below min updates min_price & negative delta");

    /* Invalid / NaN / <=100 live price ignored safely */
    float prev_last = ch.prices[ch.count - 1];
    bt_chart_anchor_live_price(&ch, NAN, now_ep + 140);
    bt_chart_anchor_live_price(&ch, 0.0, now_ep + 140);
    CHECK(fabsf(ch.prices[ch.count - 1] - prev_last) < 0.01f, "invalid live price ignored by anchor");

    /* 4. bt_net_service_select_chart uses cache + state live spot seamlessly */
    bt_state_t *st = bt_state_lock();
    st->price.price[BT_CUR_EUR] = 91234.0;
    st->price.valid = true;
    st->sys.now_epoch = now_ep + 30;
    bt_state_unlock(false);

    bt_chart_data_t sel = { 0 };
    CHECK(bt_net_service_select_chart(BT_TF_3D, BT_CUR_EUR, &sel), "select_chart instant hit on 3D");
    CHECK(sel.timeframe == BT_TF_3D && fabsf(sel.prices[sel.count - 1] - 91234.0f) < 0.5f,
          "select_chart anchored live state price");
    CHECK(!bt_net_service_select_chart(BT_TF_3D, BT_CUR_CHF, &sel), "select_chart cold miss on uncached CHF");

    /* 5. TTL expiration check for SHORT span */
    CHECK(!bt_chart_cache_span_needs_refresh(BT_CUR_EUR, BT_CHART_SPAN_SHORT, now_ep + 60, 1),
          "SHORT fresh at +60s");
    CHECK(bt_chart_cache_span_needs_refresh(BT_CUR_EUR, BT_CHART_SPAN_SHORT, now_ep + 125, 1),
          "SHORT stale after 120s TTL");
}

int main(void)
{
    bt_state_init();
    test_settings_and_order();
    test_calendar();
    test_calculator();
    test_alerts_hysteresis();
    test_nightmode_and_power();
    test_sound_router_and_synth();
    test_parsers();
    test_webui_json();
    test_formatters();
    test_round4_hardening();
    test_round5_upgrades();
    test_v130_slideshow_and_migration();
    test_v140_fast_chart_engine();

    printf("=== HOST UNIT TESTS: %d passed, %d failed (total %d) ===\n",
           g_pass, g_fail, g_pass + g_fail);
    return (g_fail == 0) ? 0 : 1;
}
