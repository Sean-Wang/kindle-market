#ifndef KINDLE_MARKET_SCHEDULE_H
#define KINDLE_MARKET_SCHEDULE_H
#include <stdint.h>
#define KM_MAX_HOLIDAYS 192
typedef struct {
    char day[11];
    int open_minute, close_minute;
} KMHoliday;
typedef struct {
    KMHoliday holidays[KM_MAX_HOLIDAYS];
    int count, first_year, last_year;
    int64_t fetched_at;
} KMCalendar;
typedef struct {
    int known, is_open, is_trading_day, closing_window;
    int64_t open_at, close_at, next_open_at, last_close_at;
    char day[11], last_close_day[11], next_open_time[64];
    /* Market clock is independent of regular-only quote/network eligibility. */
    char trading_phase[24], trading_day[11];
} KMMarket;
int km_calendar_parse(const char *text, KMCalendar *calendar);
void km_market_info(const KMCalendar *calendar, int64_t now, KMMarket *market);
int km_regular_timestamp(const KMCalendar *calendar, int64_t timestamp);
int km_is_close_timestamp(const KMCalendar *calendar, int64_t timestamp);
#endif
