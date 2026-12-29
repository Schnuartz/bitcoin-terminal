#include "bt_calendar.h"
#include <stdio.h>

static const bt_calendar_event_t s_events[] = {
    {  1,  3, 2009, "Genesis Block",              "Genesis Block" },
    {  1,  8, 2009, "Bitcoin v0.1 Release",       "Bitcoin v0.1 Released" },
    {  1, 10, 2024, "US Spot-ETF genehmigt",      "US Spot ETF Approved" },
    {  1, 12, 2009, "Erste BTC-Transaktion",      "First BTC Transaction" },
    {  2,  9, 2011, "Erstmals 1 USD Paritaet",    "First $1 Parity" },
    {  2, 16, 2021, "Erstmals 50.000 USD",        "First $50,000 BTC" },
    {  3, 12, 2020, "Schwarzer Donnerstag",       "Black Thursday" },
    {  4, 20, 2024, "4. Halving (Block 840.000)", "4th Halving (Block 840,000)" },
    {  4, 23, 2011, "Satoshi Abschieds-E-Mail",   "Satoshi Farewell Email" },
    {  5, 11, 2020, "3. Halving (Block 630.000)", "3rd Halving (Block 630,000)" },
    {  5, 22, 2010, "Bitcoin Pizza Day",          "Bitcoin Pizza Day" },
    {  6,  9, 2021, "El Salvador Bitcoin-Gesetz", "El Salvador Legal Tender Law" },
    {  7,  9, 2016, "2. Halving (Block 420.000)", "2nd Halving (Block 420,000)" },
    {  8,  1, 2017, "SegWit aktiviert (UASF)",    "SegWit Activated (UASF)" },
    {  8, 18, 2008, "bitcoin.org registriert",    "bitcoin.org Registered" },
    {  9,  7, 2021, "El Salvador Adoption",       "El Salvador Adoption Day" },
    { 10,  5, 2009, "Erster BTC-Wechselkurs",     "First BTC Exchange Rate" },
    { 10, 31, 2008, "Bitcoin Whitepaper",         "Bitcoin Whitepaper" },
    { 11,  1, 2013, "Erstmals 200 USD",           "First $200 BTC" },
    { 11, 14, 2021, "Taproot aktiviert",          "Taproot Activated" },
    { 11, 28, 2012, "1. Halving (Block 210.000)", "1st Halving (Block 210,000)" },
    { 12,  5, 2024, "Erstmals 100.000 USD",       "First $100,000 BTC" },
    { 12, 17, 2017, "ATH-Zyklus 2017",            "2017 Cycle ATH" },
    { 12, 28, 2020, "Institutionelle Welle",      "2020 Institutional Breakout" },
};

static int day_of_year_approx(int month, int day)
{
    static const int cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    if (month < 1) month = 1;
    if (month > 12) month = 12;
    return cum[month - 1] + day;
}

size_t bt_calendar_count(void)
{
    return sizeof(s_events) / sizeof(s_events[0]);
}

const bt_calendar_event_t *bt_calendar_get(size_t index)
{
    if (index >= bt_calendar_count()) return NULL;
    return &s_events[index];
}

const bt_calendar_event_t *bt_calendar_find_date(int month, int day)
{
    for (size_t i = 0; i < bt_calendar_count(); i++) {
        if (s_events[i].month == month && s_events[i].day == day) {
            return &s_events[i];
        }
    }
    return NULL;
}

const bt_calendar_event_t *bt_calendar_next_event(int month, int day, int *days_until)
{
    int today = day_of_year_approx(month, day);
    int best_delta = 400;
    const bt_calendar_event_t *best = &s_events[0];

    for (size_t i = 0; i < bt_calendar_count(); i++) {
        int ev_doy = day_of_year_approx(s_events[i].month, s_events[i].day);
        int delta = ev_doy - today;
        if (delta < 0) delta += 365;
        if (delta < best_delta) {
            best_delta = delta;
            best = &s_events[i];
        }
    }
    if (days_until) *days_until = best_delta;
    return best;
}

void bt_calendar_format(const bt_calendar_event_t *ev, int current_year, bool english, char *out, size_t out_len)
{
    if (!ev || !out || out_len == 0) return;
    int years = current_year - (int)ev->year;
    if (years < 0) years = 0;
    const char *title = english ? ev->title_en : ev->title_de;
    if (years > 0) {
        snprintf(out, out_len, "%d %s | %s", years, english ? "Yrs" : "J.", title);
    } else {
        snprintf(out, out_len, "%s", title);
    }
}
