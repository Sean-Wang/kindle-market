#define _POSIX_C_SOURCE 200809L
#include "core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
static int integer(const cJSON *item, int minimum, int maximum) {
    return cJSON_IsNumber(item) && isfinite(item->valuedouble) && item->valuedouble >= minimum &&
           item->valuedouble <= maximum && floor(item->valuedouble) == item->valuedouble;
}
static int symbol_valid(const char *symbol) {
    size_t n = symbol ? strlen(symbol) : 0;
    if (n < 1 || n > 15 || symbol[0] < 'A' || symbol[0] > 'Z')
        return 0;
    for (size_t i = 1; i < n; i++)
        if (!((symbol[i] >= 'A' && symbol[i] <= 'Z') || (symbol[i] >= '0' && symbol[i] <= '9') ||
              symbol[i] == '.' || symbol[i] == '-'))
            return 0;
    return 1;
}
static int text_valid(const char *text, size_t limit) {
    if (!text || !text[0] || strlen(text) >= limit)
        return 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++)
        if (*p < 32 || *p == 127)
            return 0;
    return 1;
}
static cJSON *parse(const char *text) {
    if (!text)
        return NULL;
    const char *end = NULL;
    return cJSON_ParseWithLengthOpts(text, strlen(text) + 1, &end, 1);
}
int64_t km_now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
int64_t km_monotonic_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
void km_day(int64_t timestamp, char output[11]) {
    time_t seconds = (time_t)(timestamp / 1000);
    struct tm tm;
    if (!localtime_r(&seconds, &tm)) {
        output[0] = 0;
        return;
    }
    strftime(output, 11, "%Y-%m-%d", &tm);
}
void km_quote_time(int64_t timestamp, char output[64]) {
    time_t seconds = (time_t)(timestamp / 1000);
    struct tm tm;
    if (!localtime_r(&seconds, &tm)) {
        output[0] = 0;
        return;
    }
    strftime(output, 64, "%m/%d %H:%M:%S ET", &tm);
}
int km_symbol_index(const KMSettings *settings, const char *symbol) {
    if (!symbol)
        return -1;
    for (int i = 0; i < settings->count; i++)
        if (!strcmp(settings->stocks[i].symbol, symbol))
            return i;
    return -1;
}
int km_parse_settings(const char *text, KMSettings *settings) {
    cJSON *json = parse(text);
    if (!json)
        return -1;
    KMSettings next = {0};
    int result = -1;
    cJSON *version = cJSON_GetObjectItemCaseSensitive(json, "version"),
          *stocks = cJSON_GetObjectItemCaseSensitive(json, "stocks"),
          *layout = cJSON_GetObjectItemCaseSensitive(json, "layout"),
          *display = cJSON_GetObjectItemCaseSensitive(json, "displaySeconds"),
          *snapshot = cJSON_GetObjectItemCaseSensitive(json, "snapshotSeconds"),
          *page = cJSON_GetObjectItemCaseSensitive(json, "pageSize");
    if (!integer(version, 1, 1) || !cJSON_IsArray(stocks) || cJSON_GetArraySize(stocks) < 1 ||
        cJSON_GetArraySize(stocks) > KM_MAX_STOCKS || !cJSON_IsString(layout) ||
        (strcmp(layout->valuestring, "grid") && strcmp(layout->valuestring, "list")) ||
        !integer(display, 15, 300) || !integer(snapshot, 60, 3600) || !integer(page, 6, 6))
        goto done;
    next.grid = !strcmp(layout->valuestring, "grid");
    next.display_seconds = display->valueint;
    next.snapshot_seconds = snapshot->valueint;
    next.page_size = page->valueint;
    if ((next.display_seconds != 15 && next.display_seconds != 30 && next.display_seconds != 60 &&
         next.display_seconds != 300) ||
        next.page_size != 6)
        goto done;
    cJSON *item;
    cJSON_ArrayForEach(item, stocks) {
        cJSON *s = cJSON_GetObjectItemCaseSensitive(item, "symbol"),
              *n = cJSON_GetObjectItemCaseSensitive(item, "name");
        if (!cJSON_IsString(s) || !cJSON_IsString(n) || !symbol_valid(s->valuestring) ||
            !text_valid(n->valuestring, KM_MAX_NAME) || km_symbol_index(&next, s->valuestring) >= 0)
            goto done;
        KMStock *stock = &next.stocks[next.count++];
        snprintf(stock->symbol, sizeof(stock->symbol), "%s", s->valuestring);
        snprintf(stock->name, sizeof(stock->name), "%s", n->valuestring);
    }
    *settings = next;
    result = 0;
done:
    cJSON_Delete(json);
    return result;
}
cJSON *km_settings_json(const KMSettings *settings) {
    cJSON *json = cJSON_CreateObject(), *items = cJSON_AddArrayToObject(json, "stocks");
    cJSON_AddNumberToObject(json, "version", 1);
    cJSON_AddStringToObject(json, "layout", settings->grid ? "grid" : "list");
    cJSON_AddNumberToObject(json, "displaySeconds", settings->display_seconds);
    cJSON_AddNumberToObject(json, "snapshotSeconds", settings->snapshot_seconds);
    cJSON_AddNumberToObject(json, "pageSize", settings->page_size);
    for (int i = 0; i < settings->count; i++) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "symbol", settings->stocks[i].symbol);
        cJSON_AddStringToObject(item, "name", settings->stocks[i].name);
        cJSON_AddItemToArray(items, item);
    }
    return json;
}
int km_apply_quote(KMStock *stock, const cJSON *quote, int64_t now) {
    const cJSON *price = cJSON_GetObjectItemCaseSensitive(quote, "c"),
                *previous = cJSON_GetObjectItemCaseSensitive(quote, "pc"),
                *time = cJSON_GetObjectItemCaseSensitive(quote, "t");
    if (!cJSON_IsNumber(price) || !isfinite(price->valuedouble) || price->valuedouble <= 0 ||
        price->valuedouble > 1e12 || !cJSON_IsNumber(previous) ||
        !isfinite(previous->valuedouble) || previous->valuedouble <= 0 ||
        previous->valuedouble > 1e12 || !cJSON_IsNumber(time) || !isfinite(time->valuedouble) ||
        time->valuedouble < 946684800 || time->valuedouble > (double)(now + 60000) / 1000)
        return -1;
    int64_t timestamp = (int64_t)(time->valuedouble * 1000);
    char day[11];
    km_day(timestamp, day);
    if (!stock->has_previous || strcmp(day, stock->reference_day) >= 0) {
        stock->previous = previous->valuedouble;
        stock->has_previous = 1;
        memcpy(stock->reference_day, day, sizeof(day));
    }
    if (!stock->has_price || timestamp >= stock->quoted_at) {
        stock->price = price->valuedouble;
        stock->quoted_at = timestamp;
        stock->received_at = now;
        stock->has_price = 1;
    }
    stock->error[0] = 0;
    return 0;
}
int km_apply_trade(KMStock *stock, double price, int64_t timestamp, int64_t now) {
    if (!isfinite(price) || price <= 0 || price > 1e12 || timestamp < 946684800000LL ||
        timestamp > now + 60000 || (stock->has_price && timestamp < stock->quoted_at))
        return -1;
    stock->price = price;
    stock->quoted_at = timestamp;
    stock->received_at = now;
    stock->has_price = 1;
    stock->error[0] = 0;
    return 0;
}
int km_reference_valid(const KMStock *stock) {
    char day[11];
    if (!stock->has_price || !stock->has_previous || stock->previous <= 0)
        return 0;
    km_day(stock->quoted_at, day);
    return !strcmp(day, stock->reference_day);
}
void km_book_init(KMBook *book, const KMSettings *settings) {
    memset(book, 0, sizeof(*book));
    pthread_mutex_init(&book->mutex, NULL);
    book->settings = *settings;
    snprintf(book->connection, sizeof(book->connection), "connecting");
    book->generation = 1;
}
void km_book_replace_settings(KMBook *book, const KMSettings *settings) {
    pthread_mutex_lock(&book->mutex);
    KMSettings updated = *settings;
    for (int i = 0; i < updated.count; i++) {
        int old = km_symbol_index(&book->settings, updated.stocks[i].symbol);
        if (old >= 0) {
            char name[KM_MAX_NAME];
            memcpy(name, updated.stocks[i].name, sizeof(name));
            updated.stocks[i] = book->settings.stocks[old];
            memcpy(updated.stocks[i].name, name, sizeof(name));
        }
    }
    book->settings = updated;
    book->generation++;
    book->dirty = 1;
    book->revision++;
    pthread_mutex_unlock(&book->mutex);
}
void km_mark_connection(KMBook *book, const char *status) {
    pthread_mutex_lock(&book->mutex);
    snprintf(book->connection, sizeof(book->connection), "%s", status);
    pthread_mutex_unlock(&book->mutex);
}
static void number_or_null(cJSON *item, const char *key, int valid, double number) {
    if (valid)
        cJSON_AddNumberToObject(item, key, number);
    else
        cJSON_AddNullToObject(item, key);
}
cJSON *km_state_json(KMBook *book) {
    pthread_mutex_lock(&book->mutex);
    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "mode", book->demo ? "demo" : "live");
    cJSON_AddStringToObject(json, "connection", book->connection);
    cJSON_AddNumberToObject(json, "generatedAt", (double)km_now_ms());
    cJSON_AddItemToObject(json, "settings", km_settings_json(&book->settings));
    KMMarket market;
    km_market_info(&book->calendar, km_now_ms(), &market);
    cJSON *session = cJSON_AddObjectToObject(json, "market");
    cJSON_AddStringToObject(session, "phase",
                            book->demo             ? "demo"
                            : !market.known        ? "calendar_unavailable"
                            : book->closing_active ? "closing"
                            : market.is_open       ? "regular"
                                                   : "closed");
    cJSON_AddStringToObject(session, "nextOpenTime", market.next_open_time);
    cJSON_AddStringToObject(session, "tradingPhase", book->demo ? "demo" : market.trading_phase);
    cJSON_AddStringToObject(session, "tradingDay", market.trading_day);
    cJSON_AddStringToObject(session, "quoteScope", "regular");
    cJSON_AddBoolToObject(session, "manualOnly", book->manual_only);
    cJSON_AddNumberToObject(session, "nextOpenAt", (double)market.next_open_at);
    cJSON_AddNumberToObject(session, "closeAt", (double)market.close_at);
    cJSON_AddNumberToObject(json, "networkRequests", (double)book->external_requests);
    cJSON *manual = cJSON_AddObjectToObject(json, "manualRefresh");
    cJSON_AddStringToObject(manual, "phase",
                            book->manual_active    ? "running"
                            : book->manual_pending ? "queued"
                                                   : "idle");
    cJSON_AddNumberToObject(manual, "total", book->manual_total);
    cJSON_AddNumberToObject(manual, "completed", book->manual_done);
    cJSON_AddNumberToObject(manual, "failed", book->manual_failed);
    cJSON_AddBoolToObject(manual, "saveFailed", book->manual_save_failed);
    cJSON_AddNumberToObject(manual, "finishedAt", (double)book->manual_finished_at);
    cJSON *rows = cJSON_AddArrayToObject(json, "rows");
    for (int i = 0; i < book->settings.count; i++) {
        KMStock *s = &book->settings.stocks[i];
        int valid = km_reference_valid(s);
        cJSON *row = cJSON_CreateObject();
        cJSON_AddStringToObject(row, "symbol", s->symbol);
        cJSON_AddStringToObject(row, "name", s->name);
        number_or_null(row, "price", s->has_price, s->price);
        number_or_null(row, "previousClose", valid, s->previous);
        number_or_null(row, "changePercent", valid,
                       valid ? (s->price - s->previous) / s->previous * 100 : 0);
        number_or_null(row, "quotedAt", s->has_price, (double)s->quoted_at);
        cJSON_AddBoolToObject(row, "referencePending", s->has_price && !valid);
        char stamp[64] = "";
        if (s->has_price)
            km_quote_time(s->quoted_at, stamp);
        cJSON_AddStringToObject(row, "quoteTime", stamp);
        cJSON_AddStringToObject(row, "error", s->error);
        char day[11] = "";
        if (s->has_price)
            km_day(s->quoted_at, day);
        cJSON_AddStringToObject(row, "priceLabel",
                                !s->has_price ? "等待开盘报价"
                                : km_is_close_timestamp(&book->calendar, s->quoted_at) ? "收盘"
                                : market.is_open && !strcmp(day, market.day)           ? "盘中"
                                                                             : "最近盘中");
        int older = s->has_price && (market.is_open ? km_now_ms() - s->quoted_at > 180000
                                                    : !market.known || !market.last_close_day[0] ||
                                                          strcmp(day, market.last_close_day) < 0);
        cJSON_AddBoolToObject(row, "olderQuote", older);
        cJSON_AddItemToArray(rows, row);
    }
    pthread_mutex_unlock(&book->mutex);
    return json;
}
cJSON *km_cache_json(KMBook *book) {
    pthread_mutex_lock(&book->mutex);
    cJSON *root = cJSON_CreateObject(), *rows = cJSON_AddArrayToObject(root, "rows");
    cJSON_AddNumberToObject(root, "version", 1);
    for (int i = 0; i < book->settings.count; i++) {
        KMStock *s = &book->settings.stocks[i];
        if (!s->has_price)
            continue;
        cJSON *row = cJSON_CreateObject();
        cJSON_AddStringToObject(row, "symbol", s->symbol);
        cJSON_AddNumberToObject(row, "price", s->price);
        cJSON_AddNumberToObject(row, "quotedAt", (double)s->quoted_at);
        cJSON_AddNumberToObject(row, "receivedAt", (double)s->received_at);
        number_or_null(row, "previousClose", s->has_previous, s->previous);
        cJSON_AddStringToObject(row, "referenceDay", s->reference_day);
        cJSON_AddItemToArray(rows, row);
    }
    pthread_mutex_unlock(&book->mutex);
    return root;
}
int km_cache_restore(KMBook *book, const char *text) {
    cJSON *json = parse(text);
    if (!json)
        return -1;
    cJSON *version = cJSON_GetObjectItemCaseSensitive(json, "version"),
          *rows = cJSON_GetObjectItemCaseSensitive(json, "rows");
    if (!integer(version, 1, 1) || !cJSON_IsArray(rows) ||
        cJSON_GetArraySize(rows) > KM_MAX_STOCKS) {
        cJSON_Delete(json);
        return -1;
    }
    pthread_mutex_lock(&book->mutex);
    cJSON *row;
    cJSON_ArrayForEach(row, rows) {
        cJSON *symbol = cJSON_GetObjectItemCaseSensitive(row, "symbol"),
              *price = cJSON_GetObjectItemCaseSensitive(row, "price"),
              *ts = cJSON_GetObjectItemCaseSensitive(row, "quotedAt"),
              *received = cJSON_GetObjectItemCaseSensitive(row, "receivedAt"),
              *previous = cJSON_GetObjectItemCaseSensitive(row, "previousClose"),
              *day = cJSON_GetObjectItemCaseSensitive(row, "referenceDay");
        int index =
            cJSON_IsString(symbol) ? km_symbol_index(&book->settings, symbol->valuestring) : -1;
        if (index < 0 || !cJSON_IsNumber(price) || !isfinite(price->valuedouble) ||
            price->valuedouble <= 0 || price->valuedouble > 1e12 || !cJSON_IsNumber(ts) ||
            !isfinite(ts->valuedouble) || ts->valuedouble < 946684800000.0 ||
            ts->valuedouble > (double)km_now_ms() + 60000)
            continue;
        if (!km_regular_timestamp(&book->calendar, (int64_t)ts->valuedouble))
            continue;
        KMStock *s = &book->settings.stocks[index];
        s->price = price->valuedouble;
        s->has_price = 1;
        s->quoted_at = (int64_t)ts->valuedouble;
        s->received_at = cJSON_IsNumber(received) && isfinite(received->valuedouble) &&
                                 received->valuedouble >= 0 &&
                                 received->valuedouble <= (double)km_now_ms() + 60000
                             ? (int64_t)received->valuedouble
                             : 0;
        if (cJSON_IsNumber(previous) && isfinite(previous->valuedouble) &&
            previous->valuedouble > 0 && previous->valuedouble <= 1e12 && cJSON_IsString(day) &&
            strlen(day->valuestring) == 10) {
            s->previous = previous->valuedouble;
            s->has_previous = 1;
            memcpy(s->reference_day, day->valuestring, 11);
        }
    }
    pthread_mutex_unlock(&book->mutex);
    cJSON_Delete(json);
    return 0;
}
char *km_read_file(const char *path, size_t maximum) {
    FILE *file = fopen(path, "rb");
    if (!file)
        return NULL;
    if (fseek(file, 0, SEEK_END) || ftell(file) < 0 || (size_t)ftell(file) > maximum) {
        fclose(file);
        return NULL;
    }
    size_t n = (size_t)ftell(file);
    rewind(file);
    char *text = malloc(n + 1);
    if (!text) {
        fclose(file);
        return NULL;
    }
    if (fread(text, 1, n, file) != n) {
        free(text);
        fclose(file);
        return NULL;
    }
    text[n] = 0;
    fclose(file);
    if (memchr(text, 0, n)) {
        free(text);
        return NULL;
    }
    return text;
}
int km_atomic_write(const char *path, const char *text) {
    char temp[1024];
    if (snprintf(temp, sizeof(temp), "%s.tmp.XXXXXX", path) >= (int)sizeof(temp))
        return -1;
    int fd = mkstemp(temp);
    if (fd < 0)
        return -1;
    size_t n = strlen(text), offset = 0;
    while (offset < n) {
        ssize_t count = write(fd, text + offset, n - offset);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0) {
            close(fd);
            unlink(temp);
            return -1;
        }
        offset += (size_t)count;
    }
    int result = fsync(fd);
    if (close(fd))
        result = -1;
    if (!result)
        result = rename(temp, path);
    if (result)
        unlink(temp);
    return result;
}
