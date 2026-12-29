#include "bt_wifi_qr.h"
#include <ctype.h>
#include <string.h>

static bool is_wifi_prefix(const char *s)
{
    if (!s) return false;
    return (tolower((unsigned char)s[0]) == 'w' &&
            tolower((unsigned char)s[1]) == 'i' &&
            tolower((unsigned char)s[2]) == 'f' &&
            tolower((unsigned char)s[3]) == 'i' &&
            s[4] == ':');
}

static size_t read_unescaped(const char **pp, char *out, size_t out_cap)
{
    const char *p = *pp;
    size_t n = 0;
    while (*p && *p != ';') {
        char ch = *p++;
        if (ch == '\\') {
            if (*p == ';' || *p == ':' || *p == '\\' || *p == ',') {
                ch = *p++;
            } else if (*p == '\0') {
                break;
            }
        }
        if (out && n + 1 < out_cap) {
            out[n] = ch;
        }
        n++;
    }
    if (out && out_cap > 0) {
        size_t term = (n < out_cap) ? n : (out_cap - 1);
        out[term] = '\0';
    }
    if (*p == ';') p++;
    *pp = p;
    return n;
}

bool bt_parse_wifi_qr(const char *payload,
                      char *ssid, size_t ssid_len,
                      char *pass, size_t pass_len,
                      bool *hidden)
{
    if (!payload || !ssid || ssid_len < 2) return false;
    if (pass && pass_len > 0) pass[0] = '\0';
    ssid[0] = '\0';
    if (hidden) *hidden = false;

    if (!is_wifi_prefix(payload)) return false;

    const char *p = payload + 5;
    bool got_ssid = false;
    bool is_nopass = false;
    size_t raw_ssid_len = 0;
    size_t raw_pass_len = 0;

    while (*p && *p != ';') {
        char key = (char)toupper((unsigned char)*p++);
        if (*p != ':') {
            /* malformed field, skip to next ';' */
            while (*p && *p != ';') p++;
            if (*p == ';') p++;
            continue;
        }
        p++; /* skip ':' */

        if (key == 'S') {
            raw_ssid_len = read_unescaped(&p, ssid, ssid_len);
            got_ssid = true;
        } else if (key == 'P') {
            raw_pass_len = read_unescaped(&p, pass, pass_len);
        } else if (key == 'T') {
            char tbuf[16] = { 0 };
            read_unescaped(&p, tbuf, sizeof(tbuf));
            if (tolower((unsigned char)tbuf[0]) == 'n' &&
                tolower((unsigned char)tbuf[1]) == 'o' &&
                tolower((unsigned char)tbuf[2]) == 'p') {
                is_nopass = true;
            }
        } else if (key == 'H') {
            char hbuf[16] = { 0 };
            read_unescaped(&p, hbuf, sizeof(hbuf));
            if (hidden) {
                *hidden = (tolower((unsigned char)hbuf[0]) == 't' || hbuf[0] == '1');
            }
        } else {
            read_unescaped(&p, NULL, 0);
        }
    }

    if (!got_ssid || raw_ssid_len == 0 || raw_ssid_len > 32 || raw_ssid_len >= ssid_len) {
        ssid[0] = '\0';
        if (pass && pass_len > 0) pass[0] = '\0';
        return false;
    }
    if (is_nopass) {
        if (pass && pass_len > 0) pass[0] = '\0';
        raw_pass_len = 0;
    }
    if (raw_pass_len > 63 || (pass && pass_len > 0 && raw_pass_len >= pass_len)) {
        ssid[0] = '\0';
        if (pass && pass_len > 0) pass[0] = '\0';
        return false;
    }
    return true;
}
