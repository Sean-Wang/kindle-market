#define _POSIX_C_SOURCE 200809L
#include "market.h"
#include "cJSON.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <math.h>
static int date_tm(const char *text, struct tm *out) {
    int year, month, day, used = 0;
    if (!text || strlen(text) != 10 ||
        sscanf(text, "%4d-%2d-%2d%n", &year, &month, &day, &used) != 3 || used != 10 ||
        year < 2000 || year > 2100 || month < 1 || month > 12 || day < 1 || day > 31)
        return -1;
    struct tm tm = {0};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = 12;
    tm.tm_isdst = -1;
    if (mktime(&tm) == (time_t)-1 || tm.tm_year != year - 1900 || tm.tm_mon != month - 1 ||
        tm.tm_mday != day)
        return -1;
    *out = tm;
    return 0;
}
static int parse_hours(const char *text, int *open, int *close) {
    if (!text[0]) {
        *open = *close = 0;
        return 0;
    }
    int oh, om, ch, cm, used = 0;
    if (sscanf(text, "%2d:%2d-%2d:%2d%n", &oh, &om, &ch, &cm, &used) != 4 ||
        used != (int)strlen(text) || oh < 0 || oh > 23 || ch < 0 || ch > 23 || om < 0 || om > 59 ||
        cm < 0 || cm > 59)
        return -1;
    *open = oh * 60 + om;
    *close = ch * 60 + cm;
    return *open >= 240 && *close > *open && *close <= 960 ? 0 : -1;
}
int km_calendar_parse(const char *text, KMCalendar *calendar) {
    if (!text)
        return -1;
    cJSON *json = cJSON_ParseWithLengthOpts(text, strlen(text) + 1, NULL, 1);
    if (!json)
        return -1;
    cJSON *exchange = cJSON_GetObjectItemCaseSensitive(json, "exchange"),
          *zone = cJSON_GetObjectItemCaseSensitive(json, "timezone"),
          *rows = cJSON_GetObjectItemCaseSensitive(json, "data"),
          *fetched = cJSON_GetObjectItemCaseSensitive(json, "fetchedAt");
    KMCalendar next = {0};
    next.first_year = 2101;
    int result = -1;
    if (!cJSON_IsString(exchange) || strcmp(exchange->valuestring, "US") || !cJSON_IsString(zone) ||
        strcmp(zone->valuestring, "America/New_York") || !cJSON_IsArray(rows) ||
        cJSON_GetArraySize(rows) < 1 || cJSON_GetArraySize(rows) > KM_MAX_HOLIDAYS ||
        !cJSON_IsNumber(fetched) || !isfinite(fetched->valuedouble) ||
        fetched->valuedouble < 946684800000.0 || fetched->valuedouble > 4102444800000.0)
        goto done;
    next.fetched_at = (int64_t)fetched->valuedouble;
    cJSON *row;
    cJSON_ArrayForEach(row, rows) {
        cJSON *date = cJSON_GetObjectItemCaseSensitive(row, "atDate"),
              *hours = cJSON_GetObjectItemCaseSensitive(row, "tradingHour");
        struct tm tm;
        if (!cJSON_IsString(date) || !cJSON_IsString(hours) || date_tm(date->valuestring, &tm))
            goto done;
        for (int i = 0; i < next.count; i++)
            if (!strcmp(next.holidays[i].day, date->valuestring))
                goto done;
        KMHoliday *holiday = &next.holidays[next.count];
        if (parse_hours(hours->valuestring, &holiday->open_minute, &holiday->close_minute))
            goto done;
        memcpy(holiday->day, date->valuestring, 11);
        next.count++;
        int year = tm.tm_year + 1900;
        if (year < next.first_year)
            next.first_year = year;
        if (year > next.last_year)
            next.last_year = year;
    }
    *calendar = next;
    result = 0;
done:
    cJSON_Delete(json);
    return result;
}
static int hours_for_day(const KMCalendar *calendar, const struct tm *tm, int *open, int *close) {
    int year = tm->tm_year + 1900;
    if (!calendar->count || year < calendar->first_year || year > calendar->last_year)
        return -1;
    *open = *close = 0;
    if (tm->tm_wday == 0 || tm->tm_wday == 6)
        return 0;
    char day[11];
    strftime(day, sizeof(day), "%Y-%m-%d", tm);
    for (int i = 0; i < calendar->count; i++) {
        if (!strcmp(calendar->holidays[i].day, day)) {
            *open = calendar->holidays[i].open_minute;
            *close = calendar->holidays[i].close_minute;
            return *close > *open ? 1 : 0;
        }
    }
    *open = 570;
    *close = 960;
    return 1;
}
static int64_t at_minute(struct tm tm, int minute) {
    tm.tm_hour = minute / 60;
    tm.tm_min = minute % 60;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    time_t value = mktime(&tm);
    return value == (time_t)-1 ? 0 : (int64_t)value * 1000;
}
static int move_day(struct tm *tm, int step) {
    tm->tm_mday += step;
    tm->tm_hour = 12;
    tm->tm_min = tm->tm_sec = 0;
    tm->tm_isdst = -1;
    return mktime(tm) == (time_t)-1 ? -1 : 0;
}
static void trading_clock(const KMCalendar *calendar, int64_t now, const struct tm *local,
                          KMMarket *market) {
    /* Nasdaq 23/5 launched on 2026-12-06 at 21:00 New York time. */
    struct tm launch = {0};
    launch.tm_year = 126;
    launch.tm_mon = 11;
    launch.tm_mday = 6;
    if (now < at_minute(launch, 1260)) {
        snprintf(market->trading_phase, sizeof(market->trading_phase), "%s",
                 market->is_open ? "regular" : "closed");
        memcpy(market->trading_day, market->day, sizeof(market->day));
        return;
    }
    struct tm trade_day = *local;
    int minute = local->tm_hour * 60 + local->tm_min;
    if (minute >= 1200 && move_day(&trade_day, 1))
        return;
    int open, close;
    int day = hours_for_day(calendar, &trade_day, &open, &close);
    if (day < 0)
        return;
    strftime(market->trading_day, sizeof(market->trading_day), "%Y-%m-%d", &trade_day);
    const char *phase = "closed";
    if (market->is_open) {
        phase = "regular";
    } else if (day) {
        if (minute >= 1200 && minute < 1260) {
            int today_open, today_close;
            if (hours_for_day(calendar, local, &today_open, &today_close) == 1)
                phase = "maintenance";
        } else if (open != 570 || close != 960) {
            /* Regular holiday hours do not establish extended holiday hours. */
            phase = "schedule_unconfirmed";
        } else if (minute >= 1260 || minute < 240) {
            phase = "overnight";
        } else if (minute < open) {
            phase = "pre_market";
        } else if (minute >= close) {
            phase = "post_market";
        }
    }
    snprintf(market->trading_phase, sizeof(market->trading_phase), "%s", phase);
}
void km_market_info(const KMCalendar *calendar, int64_t now, KMMarket *market) {
    memset(market, 0, sizeof(*market));
    snprintf(market->trading_phase, sizeof(market->trading_phase), "calendar_unavailable");
    time_t seconds = (time_t)(now / 1000);
    struct tm tm;
    if (!localtime_r(&seconds, &tm))
        return;
    strftime(market->day, sizeof(market->day), "%Y-%m-%d", &tm);
    int open, close, day = hours_for_day(calendar, &tm, &open, &close);
    if (day < 0)
        return;
    market->known = 1;
    market->is_trading_day = day;
    if (day) {
        market->open_at = at_minute(tm, open);
        market->close_at = at_minute(tm, close);
        market->is_open = now >= market->open_at && now < market->close_at;
        market->closing_window = now >= market->close_at + 30000 && now < market->close_at + 600000;
    }
    struct tm future = tm;
    for (int i = 0; i < 32; i++) {
        int result = hours_for_day(calendar, &future, &open, &close);
        if (result < 0)
            break;
        if (result && at_minute(future, open) > now) {
            market->next_open_at = at_minute(future, open);
            time_t at = (time_t)(market->next_open_at / 1000);
            struct tm next;
            if (localtime_r(&at, &next))
                strftime(market->next_open_time, sizeof(market->next_open_time), "%m/%d %H:%M ET",
                         &next);
            break;
        }
        if (move_day(&future, 1))
            break;
    }
    struct tm past = tm;
    for (int i = 0; i < 32; i++) {
        int result = hours_for_day(calendar, &past, &open, &close);
        if (result < 0)
            break;
        if (result && at_minute(past, close) <= now) {
            market->last_close_at = at_minute(past, close);
            strftime(market->last_close_day, sizeof(market->last_close_day), "%Y-%m-%d", &past);
            break;
        }
        if (move_day(&past, -1))
            break;
    }
    trading_clock(calendar, now, &tm, market);
}
int km_regular_timestamp(const KMCalendar *calendar, int64_t timestamp) {
    time_t seconds = (time_t)(timestamp / 1000);
    struct tm tm;
    if (!localtime_r(&seconds, &tm))
        return 0;
    int open, close;
    if (hours_for_day(calendar, &tm, &open, &close) != 1)
        return 0;
    return timestamp >= at_minute(tm, open) && timestamp <= at_minute(tm, close);
}
int km_is_close_timestamp(const KMCalendar *calendar, int64_t timestamp) {
    time_t seconds = (time_t)(timestamp / 1000);
    struct tm tm;
    if (!localtime_r(&seconds, &tm))
        return 0;
    int open, close;
    return hours_for_day(calendar, &tm, &open, &close) == 1 && timestamp == at_minute(tm, close);
}
