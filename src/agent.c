#define _POSIX_C_SOURCE 200809L
#include "core.h"
#include <curl/curl.h>
#include <curl/websockets.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <stdint.h>
#include <stdatomic.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <math.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
static _Atomic int running = 1;
static KMBook book;
static char app_root[700], api_key[160], ca_path[800], session_token[65];
static int listen_port = 8641, demo_mode = 0, manual_only_mode = 0;
typedef enum { REQUEST_REGULAR, REQUEST_CLOSING, REQUEST_MANUAL } RequestKind;
typedef struct {
    RequestKind kind;
    char day[11];
} RequestGate;
typedef struct {
    char day[11], symbols[KM_MAX_STOCKS][16];
    int count;
} ClosingLedger;
static pthread_mutex_t cache_save_mutex = PTHREAD_MUTEX_INITIALIZER;
static int save_cache(void);
static ClosingLedger closing_ledger;
static int closing_ledger_ok = 1;
static KMMarket current_market(void) {
    KMMarket market;
    pthread_mutex_lock(&book.mutex);
    km_market_info(&book.calendar, km_now_ms(), &market);
    pthread_mutex_unlock(&book.mutex);
    return market;
}
static int request_allowed(RequestKind kind, const char *day) {
    KMMarket market = current_market();
    if (kind == REQUEST_MANUAL) {
        pthread_mutex_lock(&book.mutex);
        int active = book.manual_active;
        pthread_mutex_unlock(&book.mutex);
        return market.known && active;
    }
    return market.known &&
           (kind == REQUEST_CLOSING ? market.closing_window && day && !strcmp(day, market.day)
                                    : market.is_open);
}
static void record_request(void) {
    pthread_mutex_lock(&book.mutex);
    book.external_requests++;
    pthread_mutex_unlock(&book.mutex);
}

static int64_t next_request_ms = 0, last_client_ms = 0;
static _Atomic int64_t cooldown_ms = 0;
static void stop_signal(int number) {
    (void)number;
    atomic_store(&running, 0);
}
static void pause_ms(int64_t milliseconds) {
    int64_t end = km_monotonic_ms() + milliseconds;
    while (atomic_load(&running) && km_monotonic_ms() < end) {
        struct timespec t = {0, 100000000};
        nanosleep(&t, NULL);
    }
}
static void path_for(char *target, size_t capacity, const char *file) {
    snprintf(target, capacity, "%s/%s", app_root, file);
}
static int random_bytes(unsigned char *output, size_t size) {
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0)
        return -1;
    size_t offset = 0;
    while (offset < size) {
        ssize_t n = read(fd, output + offset, size - offset);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            close(fd);
            return -1;
        }
        offset += (size_t)n;
    }
    close(fd);
    return 0;
}
static int read_key(void) {
    char file[900];
    path_for(file, sizeof(file), "secrets.json");
    char *text = km_read_file(file, 4096);
    if (!text)
        return -1;
    cJSON *json = cJSON_ParseWithLengthOpts(text, strlen(text) + 1, NULL, 1);
    free(text);
    cJSON *key = cJSON_GetObjectItemCaseSensitive(json, "finnhubKey");
    int valid = cJSON_IsString(key) && strlen(key->valuestring) >= 16 &&
                strlen(key->valuestring) < sizeof(api_key);
    if (valid) {
        for (const char *p = key->valuestring; *p; p++)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                  (*p >= '0' && *p <= '9') || *p == '_' || *p == '-'))
                valid = 0;
    }
    if (valid)
        snprintf(api_key, sizeof(api_key), "%s", key->valuestring);
    cJSON_Delete(json);
    return valid ? 0 : -1;
}
static int transfer_progress(void *user, curl_off_t total, curl_off_t received,
                             curl_off_t sent_total, curl_off_t sent) {
    RequestGate *gate = user;
    (void)total;
    (void)received;
    (void)sent_total;
    (void)sent;
    return atomic_load(&running) &&
                   request_allowed(gate ? gate->kind : REQUEST_REGULAR, gate ? gate->day : NULL)
               ? 0
               : 1;
}
static void configure_curl(CURL *curl) {
    curl_easy_setopt(curl, CURLOPT_CAINFO, ca_path);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, transfer_progress);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "KindleMarket/1.0");
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
}
typedef struct {
    char *data;
    size_t length;
} Memory;
static size_t collect_body(char *input, size_t unit, size_t count, void *opaque) {
    Memory *m = opaque;
    if (unit && count > SIZE_MAX / unit)
        return 0;
    size_t n = unit * count;
    if (n > KM_BODY_LIMIT - m->length || memchr(input, 0, n))
        return 0;
    char *next = realloc(m->data, m->length + n + 1);
    if (!next)
        return 0;
    m->data = next;
    memcpy(next + m->length, input, n);
    m->length += n;
    next[m->length] = 0;
    return n;
}
static void row_error(const char *symbol, const char *error) {
    pthread_mutex_lock(&book.mutex);
    int index = km_symbol_index(&book.settings, symbol);
    if (index >= 0)
        snprintf(book.settings.stocks[index].error, sizeof(book.settings.stocks[index].error), "%s",
                 error);
    pthread_mutex_unlock(&book.mutex);
}
static int apply_snapshot(const char *symbol, const cJSON *json) {
    int valid = -1;
    pthread_mutex_lock(&book.mutex);
    int index = km_symbol_index(&book.settings, symbol);
    cJSON *stamp = cJSON_GetObjectItemCaseSensitive(json, "t");
    if (index >= 0 && json && cJSON_IsNumber(stamp) && isfinite(stamp->valuedouble) &&
        stamp->valuedouble >= 946684800 && stamp->valuedouble <= (double)km_now_ms() / 1000 + 60 &&
        km_regular_timestamp(&book.calendar, (int64_t)(stamp->valuedouble * 1000)) &&
        km_apply_quote(&book.settings.stocks[index], json, km_now_ms()) == 0) {
        book.dirty = 1;
        book.revision++;
        valid = 0;
    }
    pthread_mutex_unlock(&book.mutex);
    return valid;
}
static int fetch_quote(const char *symbol, RequestKind kind, const char *day) {
    pause_ms(next_request_ms - km_monotonic_ms());
    pause_ms(cooldown_ms - km_monotonic_ms());
    if (!atomic_load(&running) || !request_allowed(kind, day))
        return -1;
    next_request_ms = km_monotonic_ms() + 1300;
    CURL *curl = curl_easy_init();
    if (!curl)
        return -1;
    configure_curl(curl);
    RequestGate gate = {0};
    gate.kind = kind;
    if (day)
        snprintf(gate.day, sizeof(gate.day), "%s", day);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &gate);
    char url[300], header[220];
    snprintf(url, sizeof(url), "https://finnhub.io/api/v1/quote?symbol=%s", symbol);
    snprintf(header, sizeof(header), "X-Finnhub-Token: %s", api_key);
    struct curl_slist *headers = curl_slist_append(NULL, header);
    Memory body = {0};
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 15000L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    record_request();
    CURLcode result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    int valid = -1;
    if (result == CURLE_OK && status == 200 && body.data) {
        cJSON *json = cJSON_ParseWithLengthOpts(body.data, body.length + 1, NULL, 1);
        valid = apply_snapshot(symbol, json);
        cJSON_Delete(json);
    }
    if (status == 429) {
        cooldown_ms = km_monotonic_ms() + 60000;
        row_error(symbol, "请求受限，稍后重试");
    } else if (valid && atomic_load(&running) && request_allowed(kind, day))
        row_error(symbol, status == 401 || status == 403 ? "请检查行情权限"
                          : result == CURLE_PEER_FAILED_VERIFICATION
                              ? "证书校验失败，请检查设备日期"
                              : "报价更新失败");
    free(body.data);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return valid;
}
static int load_calendar(void) {
    char file[900];
    path_for(file, sizeof(file), "runtime/market-calendar.json");
    if (access(file, F_OK))
        path_for(file, sizeof(file), "market-calendar.json");
    char *text = km_read_file(file, 65536);
    KMCalendar next;
    int result = text ? km_calendar_parse(text, &next) : -1;
    free(text);
    if (!result) {
        pthread_mutex_lock(&book.mutex);
        book.calendar = next;
        pthread_mutex_unlock(&book.mutex);
    }
    return result;
}
static int fetch_calendar(void) {
    pause_ms(next_request_ms - km_monotonic_ms());
    pause_ms(cooldown_ms - km_monotonic_ms());
    if (!atomic_load(&running) || !request_allowed(0, NULL))
        return -1;
    next_request_ms = km_monotonic_ms() + 1300;
    CURL *curl = curl_easy_init();
    if (!curl)
        return -1;
    configure_curl(curl);
    char header[220];
    snprintf(header, sizeof(header), "X-Finnhub-Token: %s", api_key);
    struct curl_slist *headers = curl_slist_append(NULL, header);
    Memory body = {0};
    curl_easy_setopt(curl, CURLOPT_URL,
                     "https://finnhub.io/api/v1/stock/market-holiday?exchange=US");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 15000L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    record_request();
    CURLcode result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    int valid = -1;
    if (result == CURLE_OK && status == 200 && body.data) {
        cJSON *json = cJSON_ParseWithLengthOpts(body.data, body.length + 1, NULL, 1);
        if (json) {
            cJSON_DeleteItemFromObjectCaseSensitive(json, "fetchedAt");
            cJSON_AddNumberToObject(json, "fetchedAt", (double)km_now_ms());
            char *encoded = cJSON_PrintUnformatted(json);
            KMCalendar next;
            if (encoded && !km_calendar_parse(encoded, &next)) {
                char file[900];
                path_for(file, sizeof(file), "runtime/market-calendar.json");
                if (!km_atomic_write(file, encoded)) {
                    pthread_mutex_lock(&book.mutex);
                    book.calendar = next;
                    pthread_mutex_unlock(&book.mutex);
                    valid = 0;
                }
            }
            free(encoded);
            cJSON_Delete(json);
        }
    }
    if (status == 429)
        cooldown_ms = km_monotonic_ms() + 60000;
    free(body.data);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return valid;
}
static int save_closing_ledger(void) {
    cJSON *json = cJSON_CreateObject();
    cJSON_AddNumberToObject(json, "version", 1);
    cJSON_AddStringToObject(json, "day", closing_ledger.day);
    cJSON *symbols = cJSON_AddArrayToObject(json, "attempted");
    for (int i = 0; i < closing_ledger.count; i++)
        cJSON_AddItemToArray(symbols, cJSON_CreateString(closing_ledger.symbols[i]));
    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    char file[900];
    path_for(file, sizeof(file), "runtime/closing-ledger.json");
    int result = text ? km_atomic_write(file, text) : -1;
    free(text);
    return result;
}
static void load_closing_ledger(void) {
    char file[900];
    path_for(file, sizeof(file), "runtime/closing-ledger.json");
    if (access(file, F_OK))
        return;
    char *text = km_read_file(file, 4096);
    cJSON *json = text ? cJSON_ParseWithLengthOpts(text, strlen(text) + 1, NULL, 1) : NULL;
    free(text);
    cJSON *version = cJSON_GetObjectItemCaseSensitive(json, "version"),
          *day = cJSON_GetObjectItemCaseSensitive(json, "day"),
          *symbols = cJSON_GetObjectItemCaseSensitive(json, "attempted");
    closing_ledger_ok = 0;
    if (!cJSON_IsNumber(version) || version->valuedouble != 1 || !cJSON_IsString(day) ||
        strlen(day->valuestring) != 10 || strspn(day->valuestring, "0123456789-") != 10 ||
        !cJSON_IsArray(symbols) || cJSON_GetArraySize(symbols) > KM_MAX_STOCKS)
        goto done;
    int year, month, date, used = 0;
    if (sscanf(day->valuestring, "%4d-%2d-%2d%n", &year, &month, &date, &used) != 3 || used != 10 ||
        day->valuestring[4] != '-' || day->valuestring[7] != '-' || year < 2000 || year > 2100 ||
        month < 1 || month > 12 || date < 1 || date > 31)
        goto done;
    struct tm day_check = {0};
    day_check.tm_year = year - 1900;
    day_check.tm_mon = month - 1;
    day_check.tm_mday = date;
    day_check.tm_hour = 12;
    day_check.tm_isdst = -1;
    if (mktime(&day_check) == (time_t)-1 || day_check.tm_year != year - 1900 ||
        day_check.tm_mon != month - 1 || day_check.tm_mday != date)
        goto done;
    KMMarket market = current_market();
    if (strcmp(day->valuestring, market.day) > 0)
        goto done;
    ClosingLedger next = {0};
    memcpy(next.day, day->valuestring, 11);
    cJSON *item;
    cJSON_ArrayForEach(item, symbols) {
        if (!cJSON_IsString(item))
            goto done;
        const char *symbol = item->valuestring;
        size_t length = strlen(symbol);
        if (length < 1 || length > 15 || symbol[0] < 'A' || symbol[0] > 'Z' ||
            strspn(symbol, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != length)
            goto done;
        for (int i = 0; i < next.count; i++)
            if (!strcmp(next.symbols[i], symbol))
                goto done;
        snprintf(next.symbols[next.count++], 16, "%s", symbol);
    }
    closing_ledger = next;
    closing_ledger_ok = 1;
done:
    cJSON_Delete(json);
    if (!closing_ledger_ok)
        fprintf(stderr, "收盘补抓记录无效，已暂停收盘补抓以避免重复请求。\n");
}
static int closing_attempted(const char *symbol) {
    for (int i = 0; i < closing_ledger.count; i++)
        if (!strcmp(closing_ledger.symbols[i], symbol))
            return 1;
    return 0;
}
static void closing_round(const KMMarket *market) {
    if (!closing_ledger_ok || !market->closing_window)
        return;
    if (strcmp(closing_ledger.day, market->day)) {
        memset(&closing_ledger, 0, sizeof(closing_ledger));
        memcpy(closing_ledger.day, market->day, 11);
    }
    KMSettings settings;
    pthread_mutex_lock(&book.mutex);
    settings = book.settings;
    pthread_mutex_unlock(&book.mutex);
    for (int i = 0; i < settings.count && atomic_load(&running); i++) {
        const char *symbol = settings.stocks[i].symbol;
        if (closing_attempted(symbol))
            continue;
        if (closing_ledger.count >= KM_MAX_STOCKS || !request_allowed(1, market->day))
            break;
        snprintf(closing_ledger.symbols[closing_ledger.count++], 16, "%s", symbol);
        if (save_closing_ledger()) {
            closing_ledger_ok = 0;
            fprintf(stderr, "收盘记录保存失败，已停止补抓。\n");
            break;
        }
        pthread_mutex_lock(&book.mutex);
        book.closing_active = 1;
        pthread_mutex_unlock(&book.mutex);
        if (!fetch_quote(symbol, 1, market->day) && save_cache())
            fprintf(stderr, "收盘报价保存失败，请保留设备日志。\n");
        if (cooldown_ms > km_monotonic_ms())
            break;
    }
    pthread_mutex_lock(&book.mutex);
    book.closing_active = 0;
    pthread_mutex_unlock(&book.mutex);
}
static int manual_pending(void) {
    pthread_mutex_lock(&book.mutex);
    int pending = book.manual_pending;
    pthread_mutex_unlock(&book.mutex);
    return pending;
}
static void manual_round(void) {
    KMSettings settings;
    unsigned generation;
    pthread_mutex_lock(&book.mutex);
    if (!book.manual_pending) {
        pthread_mutex_unlock(&book.mutex);
        return;
    }
    book.manual_pending = 0;
    book.manual_active = 1;
    settings = book.settings;
    generation = book.generation;
    book.manual_total = settings.count;
    book.manual_done = book.manual_failed = book.manual_save_failed = 0;
    pthread_mutex_unlock(&book.mutex);
    for (int i = 0; i < settings.count && atomic_load(&running); i++) {
        pthread_mutex_lock(&book.mutex);
        int changed = generation != book.generation;
        pthread_mutex_unlock(&book.mutex);
        if (changed || cooldown_ms > km_monotonic_ms() || !request_allowed(REQUEST_MANUAL, NULL))
            break;
        int failed = fetch_quote(settings.stocks[i].symbol, REQUEST_MANUAL, NULL) != 0;
        int save_failed = !failed && save_cache() != 0;
        pthread_mutex_lock(&book.mutex);
        book.manual_done++;
        book.manual_failed += failed;
        book.manual_save_failed |= save_failed;
        pthread_mutex_unlock(&book.mutex);
    }
    pthread_mutex_lock(&book.mutex);
    book.manual_failed += settings.count - book.manual_done;
    book.manual_active = 0;
    book.manual_finished_at = km_now_ms();
    pthread_mutex_unlock(&book.mutex);
}
static void wait_snapshot(const KMSettings *settings, unsigned generation) {
    int64_t next = km_monotonic_ms() + settings->snapshot_seconds * 1000;
    while (atomic_load(&running) && request_allowed(REQUEST_REGULAR, NULL) &&
           km_monotonic_ms() < next) {
        pthread_mutex_lock(&book.mutex);
        int changed = generation != book.generation || book.manual_pending;
        pthread_mutex_unlock(&book.mutex);
        if (changed)
            break;
        pause_ms(200);
    }
}
static void *snapshot_worker(void *unused) {
    (void)unused;
    char calendar_day[11] = "";
    while (atomic_load(&running)) {
        if (manual_pending()) {
            manual_round();
            pthread_mutex_lock(&book.mutex);
            KMSettings settings = book.settings;
            unsigned generation = book.generation;
            pthread_mutex_unlock(&book.mutex);
            if (!manual_only_mode)
                wait_snapshot(&settings, generation);
            continue;
        }
        if (manual_only_mode) {
            pause_ms(250);
            continue;
        }
        KMMarket market = current_market();
        if (!market.is_open) {
            closing_round(&market);
            pause_ms(250);
            continue;
        }
        if (strcmp(calendar_day, market.day)) {
            memcpy(calendar_day, market.day, 11);
            fetch_calendar();
            if (!closing_ledger_ok) {
                memset(&closing_ledger, 0, sizeof(closing_ledger));
                memcpy(closing_ledger.day, market.day, 11);
                closing_ledger_ok = save_closing_ledger() == 0;
            }
        }
        KMSettings settings;
        unsigned generation;
        pthread_mutex_lock(&book.mutex);
        settings = book.settings;
        generation = book.generation;
        pthread_mutex_unlock(&book.mutex);
        for (int i = 0; i < settings.count && atomic_load(&running) && request_allowed(0, NULL);
             i++) {
            if (manual_pending())
                break;
            fetch_quote(settings.stocks[i].symbol, 0, NULL);
            pthread_mutex_lock(&book.mutex);
            int changed = generation != book.generation;
            pthread_mutex_unlock(&book.mutex);
            if (changed || cooldown_ms > km_monotonic_ms())
                break;
        }
        wait_snapshot(&settings, generation);
    }
    return NULL;
}
static int send_ws_text(CURL *curl, const char *text) {
    size_t length = strlen(text);
    int64_t deadline = km_monotonic_ms() + 5000;
    while (atomic_load(&running) && request_allowed(0, NULL) && km_monotonic_ms() < deadline) {
        size_t sent = 0;
        CURLcode code = curl_ws_send(curl, text, length, &sent, 0, CURLWS_TEXT);
        if (code == CURLE_AGAIN && sent == 0) {
            pause_ms(50);
            continue;
        }
        return code == CURLE_OK && sent == length ? 0 : -1;
    }
    return -1;
}
static int subscription(CURL *curl, const char *type, const char *symbol) {
    char message[100];
    snprintf(message, sizeof(message), "{\"type\":\"%s\",\"symbol\":\"%s\"}", type, symbol);
    return send_ws_text(curl, message);
}
static int consume_message(const char *text, size_t length) {
    cJSON *json = cJSON_ParseWithLengthOpts(text, length + 1, NULL, 1);
    if (!json)
        return -1;
    cJSON *type = cJSON_GetObjectItemCaseSensitive(json, "type");
    int result = 0;
    if (cJSON_IsString(type) && !strcmp(type->valuestring, "error")) {
        km_mark_connection(&book, "restricted");
        result = 1;
    } else if (cJSON_IsString(type) && !strcmp(type->valuestring, "trade")) {
        cJSON *data = cJSON_GetObjectItemCaseSensitive(json, "data");
        if (cJSON_IsArray(data) && cJSON_GetArraySize(data) < 10000) {
            pthread_mutex_lock(&book.mutex);
            cJSON *trade;
            cJSON_ArrayForEach(trade, data) {
                cJSON *s = cJSON_GetObjectItemCaseSensitive(trade, "s"),
                      *p = cJSON_GetObjectItemCaseSensitive(trade, "p"),
                      *t = cJSON_GetObjectItemCaseSensitive(trade, "t");
                int index =
                    cJSON_IsString(s) ? km_symbol_index(&book.settings, s->valuestring) : -1;
                if (index >= 0 && cJSON_IsNumber(p) && cJSON_IsNumber(t) &&
                    isfinite(t->valuedouble) && t->valuedouble >= 946684800000.0 &&
                    t->valuedouble <= (double)km_now_ms() + 60000 &&
                    km_regular_timestamp(&book.calendar, (int64_t)t->valuedouble) &&
                    km_apply_trade(&book.settings.stocks[index], p->valuedouble,
                                   (int64_t)t->valuedouble, km_now_ms()) == 0) {
                    book.dirty = 1;
                    book.revision++;
                }
            }
            pthread_mutex_unlock(&book.mutex);
        }
    }
    cJSON_Delete(json);
    return result;
}
static void *websocket_worker(void *unused) {
    (void)unused;
    unsigned attempt = 0;
    while (atomic_load(&running)) {
        if (!request_allowed(0, NULL)) {
            km_mark_connection(&book, "market_closed");
            attempt = 0;
            pause_ms(250);
            continue;
        }
        km_mark_connection(&book, attempt ? "reconnecting" : "connecting");
        CURL *curl = curl_easy_init();
        if (!curl) {
            pause_ms(3000);
            continue;
        }
        configure_curl(curl);
        char url[300];
        snprintf(url, sizeof(url), "wss://ws.finnhub.io?token=%s", api_key);
        curl_easy_setopt(curl, CURLOPT_URL, url);
        curl_easy_setopt(curl, CURLOPT_CONNECT_ONLY, 2L);
        record_request();
        CURLcode connected = curl_easy_perform(curl);
        int restricted = 0;
        if (connected == CURLE_OK && atomic_load(&running) && request_allowed(0, NULL)) {
            KMSettings subscribed;
            unsigned generation;
            pthread_mutex_lock(&book.mutex);
            subscribed = book.settings;
            generation = book.generation;
            pthread_mutex_unlock(&book.mutex);
            int sent_ok = 1;
            for (int i = 0; i < subscribed.count; i++)
                if (subscription(curl, "subscribe", subscribed.stocks[i].symbol))
                    sent_ok = 0;
            if (sent_ok) {
                km_mark_connection(&book, "connected");
                attempt = 0;
                char *message = malloc(KM_BODY_LIMIT + 1);
                size_t used = 0;
                int64_t last_message = km_monotonic_ms();
                while (message && atomic_load(&running) && request_allowed(0, NULL) &&
                       km_monotonic_ms() - last_message < 90000) {
                    KMSettings current;
                    unsigned changed;
                    pthread_mutex_lock(&book.mutex);
                    changed = book.generation;
                    current = book.settings;
                    pthread_mutex_unlock(&book.mutex);
                    if (changed != generation) {
                        for (int i = 0; i < subscribed.count; i++)
                            if (km_symbol_index(&current, subscribed.stocks[i].symbol) < 0 &&
                                subscription(curl, "unsubscribe", subscribed.stocks[i].symbol))
                                sent_ok = 0;
                        for (int i = 0; i < current.count; i++)
                            if (km_symbol_index(&subscribed, current.stocks[i].symbol) < 0 &&
                                subscription(curl, "subscribe", current.stocks[i].symbol))
                                sent_ok = 0;
                        subscribed = current;
                        generation = changed;
                        if (!sent_ok)
                            break;
                    }
                    char buffer[8192];
                    size_t count = 0;
                    const struct curl_ws_frame *meta = NULL;
                    CURLcode code = curl_ws_recv(curl, buffer, sizeof(buffer), &count, &meta);
                    if (code == CURLE_AGAIN) {
                        pause_ms(100);
                        continue;
                    }
                    if (code != CURLE_OK || !meta)
                        break;
                    last_message = km_monotonic_ms();
                    if (meta->flags & CURLWS_CLOSE)
                        break;
                    if (meta->flags & (CURLWS_PING | CURLWS_PONG))
                        continue;
                    if (count > KM_BODY_LIMIT - used || memchr(buffer, 0, count))
                        break;
                    memcpy(message + used, buffer, count);
                    used += count;
                    message[used] = 0;
                    if (!meta->bytesleft && !(meta->flags & CURLWS_CONT)) {
                        int result = consume_message(message, used);
                        used = 0;
                        if (result == 1) {
                            restricted = 1;
                            break;
                        }
                        if (result < 0)
                            break;
                    }
                }
                free(message);
            }
        }
        curl_easy_cleanup(curl);
        if (!atomic_load(&running))
            break;
        if (!request_allowed(0, NULL)) {
            km_mark_connection(&book, "market_closed");
            attempt = 0;
            continue;
        }
        if (restricted) {
            km_mark_connection(&book, "restricted");
            pause_ms(60000);
        } else {
            km_mark_connection(&book, "reconnecting");
            int64_t delay = (int64_t)1000 << (attempt < 6 ? attempt : 6);
            if (delay > 60000)
                delay = 60000;
            attempt++;
            pause_ms(delay + (km_monotonic_ms() % 700));
        }
    }
    return NULL;
}
static int write_all(int fd, const char *data, size_t length) {
    size_t offset = 0;
    while (offset < length) {
        ssize_t n = send(fd, data + offset, length - offset, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        offset += (size_t)n;
    }
    return 0;
}
static void respond(int fd, int status, const char *type, const char *body) {
    const char *reason = status == 200   ? "OK"
                         : status == 400 ? "Bad Request"
                         : status == 403 ? "Forbidden"
                         : status == 404 ? "Not Found"
                         : status == 405 ? "Method Not Allowed"
                         : status == 429 ? "Too Many Requests"
                         : status == 503 ? "Service Unavailable"
                                         : "Internal Server Error";
    char header[1000];
    size_t length = body ? strlen(body) : 0;
    int n = snprintf(header, sizeof(header),
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: "
                     "no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: "
                     "SAMEORIGIN\r\nContent-Security-Policy: default-src 'self'; script-src "
                     "'self'; style-src 'self'; connect-src 'self'; object-src 'none'; base-uri "
                     "'none'\r\nConnection: close\r\n\r\n",
                     status, reason, type, length);
    if (n > 0 && (size_t)n < sizeof(header) && !write_all(fd, header, (size_t)n) && length)
        write_all(fd, body, length);
}
static void respond_json(int fd, cJSON *json) {
    char *body = cJSON_PrintUnformatted(json);
    respond(fd, 200, "application/json; charset=utf-8", body ? body : "{}");
    free(body);
    cJSON_Delete(json);
}
static int header_value(const char *headers, const char *name, char *output, size_t capacity) {
    size_t n = strlen(name);
    const char *line = strstr(headers, "\r\n");
    while (line && line[2]) {
        line += 2;
        if (!strncmp(line, "\r\n", 2))
            break;
        if (!strncasecmp(line, name, n) && line[n] == ':') {
            const char *start = line + n + 1;
            while (*start == ' ' || *start == '\t')
                start++;
            const char *end = strstr(start, "\r\n");
            if (!end || (size_t)(end - start) >= capacity)
                return -1;
            memcpy(output, start, (size_t)(end - start));
            output[end - start] = 0;
            return 1;
        }
        line = strstr(line, "\r\n");
    }
    return 0;
}
static int persist_settings(const KMSettings *settings) {
    char file[900];
    path_for(file, sizeof(file), "settings.json");
    cJSON *json = km_settings_json(settings);
    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    int result = text ? km_atomic_write(file, text) : -1;
    free(text);
    return result;
}
static void serve_client(int fd) {
    char request[70000];
    size_t used = 0, header_length = 0, body_length = 0;
    struct timeval timeout = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    while (used < sizeof(request) - 1) {
        ssize_t n = recv(fd, request + used, sizeof(request) - 1 - used, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        used += (size_t)n;
        request[used] = 0;
        char *end = strstr(request, "\r\n\r\n");
        if (end) {
            header_length = (size_t)(end - request) + 4;
            break;
        }
        if (used > 8192) {
            respond(fd, 400, "text/plain; charset=utf-8", "请求过长。");
            return;
        }
    }
    if (!header_length || header_length > 8192)
        return;
    char length_text[30] = "", transfer[100] = "";
    header_value(request, "Transfer-Encoding", transfer, sizeof(transfer));
    if (transfer[0]) {
        respond(fd, 400, "text/plain; charset=utf-8", "不支持此请求编码。");
        return;
    }
    if (header_value(request, "Content-Length", length_text, sizeof(length_text)) < 0)
        return;
    if (length_text[0]) {
        char *end = NULL;
        unsigned long size = strtoul(length_text, &end, 10);
        if (!end || *end || size > 32768) {
            respond(fd, 400, "text/plain; charset=utf-8", "请求内容无效。");
            return;
        }
        body_length = (size_t)size;
    }
    while (used < header_length + body_length) {
        ssize_t n = recv(fd, request + used, header_length + body_length - used, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        used += (size_t)n;
    }
    request[header_length + body_length] = 0;
    if (memchr(request + header_length, 0, body_length)) {
        respond(fd, 400, "text/plain; charset=utf-8", "请求内容无效。");
        return;
    }
    char method[12], path[256], http[16];
    if (sscanf(request, "%11s %255s %15s", method, path, http) != 3) {
        respond(fd, 400, "text/plain; charset=utf-8", "请求无效。");
        return;
    }
    char *query = strchr(path, '?');
    if (query)
        *query = 0;
    if (!strcmp(method, "GET") && !strcmp(path, "/api/state")) {
        last_client_ms = km_monotonic_ms();
        respond_json(fd, km_state_json(&book));
        return;
    }
    if (!strcmp(method, "GET") &&
        (!strcmp(path, "/") || !strcmp(path, "/app.js") || !strcmp(path, "/app.css"))) {
        char file[900];
        path_for(file, sizeof(file),
                 !strcmp(path, "/")         ? "ui/index.html"
                 : !strcmp(path, "/app.js") ? "ui/app.js"
                                            : "ui/app.css");
        char *text = km_read_file(file, 256000);
        if (!text) {
            respond(fd, 500, "text/plain; charset=utf-8", "界面文件缺失。");
            return;
        }
        if (!strcmp(path, "/")) {
            char *marker = strstr(text, "__SESSION_TOKEN__");
            if (marker) {
                size_t prefix = (size_t)(marker - text), suffix = strlen(marker + 17),
                       size = prefix + strlen(session_token) + suffix + 1;
                char *page = malloc(size);
                if (page) {
                    memcpy(page, text, prefix);
                    memcpy(page + prefix, session_token, strlen(session_token));
                    memcpy(page + prefix + strlen(session_token), marker + 17, suffix + 1);
                    free(text);
                    text = page;
                }
            }
            last_client_ms = km_monotonic_ms();
        }
        respond(fd, 200,
                !strcmp(path, "/")         ? "text/html; charset=utf-8"
                : !strcmp(path, "/app.js") ? "text/javascript; charset=utf-8"
                                           : "text/css; charset=utf-8",
                text);
        free(text);
        return;
    }
    if (strcmp(method, "POST")) {
        respond(fd, !strcmp(method, "GET") ? 404 : 405, "text/plain; charset=utf-8",
                "页面或请求方式不可用。");
        return;
    }
    char token[100] = "", host[100] = "", origin[200] = "";
    header_value(request, "X-Session-Token", token, sizeof(token));
    header_value(request, "Host", host, sizeof(host));
    header_value(request, "Origin", origin, sizeof(origin));
    char expected[200];
    snprintf(expected, sizeof(expected), "http://127.0.0.1:%d", listen_port);
    char expected_host[100];
    snprintf(expected_host, sizeof(expected_host), "127.0.0.1:%d", listen_port);
    if (strcmp(token, session_token) || strcmp(host, expected_host) ||
        (origin[0] && strcmp(origin, expected))) {
        respond(fd, 403, "text/plain; charset=utf-8", "请求验证失败。");
        return;
    }
    if (!strcmp(path, "/api/refresh")) {
        if (demo_mode || !api_key[0]) {
            respond(fd, 400, "text/plain; charset=utf-8",
                    demo_mode ? "演示模式不请求真实行情。" : "尚未配置 Finnhub Key。");
            return;
        }
        KMMarket market = current_market();
        if (!market.known) {
            respond(fd, 503, "text/plain; charset=utf-8", "交易日历需更新，暂不能校验常规报价。");
            return;
        }
        if (cooldown_ms > km_monotonic_ms()) {
            respond(fd, 429, "text/plain; charset=utf-8", "行情请求受限，请稍后再刷新。");
            return;
        }
        pthread_mutex_lock(&book.mutex);
        if (!book.manual_pending && !book.manual_active) {
            book.manual_pending = 1;
            book.manual_total = book.settings.count;
            book.manual_done = book.manual_failed = book.manual_save_failed = 0;
            book.manual_finished_at = 0;
        }
        pthread_mutex_unlock(&book.mutex);
        last_client_ms = km_monotonic_ms();
        respond_json(fd, km_state_json(&book));
        return;
    }
    if (!strcmp(path, "/api/preferences")) {
        KMSettings settings;
        if (km_parse_settings(request + header_length, &settings)) {
            respond(fd, 400, "text/plain; charset=utf-8", "自选代码、名称或显示设置无效。");
            return;
        }
        if (persist_settings(&settings)) {
            respond(fd, 500, "text/plain; charset=utf-8", "设置保存失败，原设置未改变。");
            return;
        }
        km_book_replace_settings(&book, &settings);
        last_client_ms = km_monotonic_ms();
        respond_json(fd, km_state_json(&book));
        return;
    }
    if (!strcmp(path, "/api/quit")) {
        respond(fd, 200, "application/json; charset=utf-8", "{\"ok\":true}");
        atomic_store(&running, 0);
        return;
    }
    respond(fd, 404, "text/plain; charset=utf-8", "页面不存在。");
}
static int save_cache(void) {
    if (demo_mode)
        return 0;
    pthread_mutex_lock(&cache_save_mutex);
    char file[900];
    path_for(file, sizeof(file), "runtime/cache.json");
    pthread_mutex_lock(&book.mutex);
    uint64_t revision = book.revision;
    pthread_mutex_unlock(&book.mutex);
    cJSON *json = km_cache_json(&book);
    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    int result = text ? km_atomic_write(file, text) : -1;
    free(text);
    if (!result) {
        pthread_mutex_lock(&book.mutex);
        if (book.revision == revision)
            book.dirty = 0;
        pthread_mutex_unlock(&book.mutex);
    }
    pthread_mutex_unlock(&cache_save_mutex);
    return result;
}
static void seed_demo(void) {
    const char *symbols[] = {"IVV", "QQQ", "GOOG", "SMH", "MAGS"};
    const double prices[] = {731.9, 650.99, 272.44, 440.06, 66.53},
                 previous[] = {720.02, 633.94, 270.98, 422.44, 65.06};
    book.demo = 1;
    km_mark_connection(&book, "demo");
    for (int i = 0; i < 5; i++) {
        int index = km_symbol_index(&book.settings, symbols[i]);
        if (index < 0)
            continue;
        cJSON *q = cJSON_CreateObject();
        cJSON_AddNumberToObject(q, "c", prices[i]);
        cJSON_AddNumberToObject(q, "pc", previous[i]);
        cJSON_AddNumberToObject(q, "t", 1795802316);
        km_apply_quote(&book.settings.stocks[index], q, km_now_ms());
        cJSON_Delete(q);
    }
}
int main(int argc, char **argv) {
    setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1);
    tzset();
    int once = 0, check = 0, stay = 0;
    snprintf(app_root, sizeof(app_root), ".");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--root") && i + 1 < argc) {
            if (strlen(argv[i + 1]) >= sizeof(app_root))
                return 1;
            snprintf(app_root, sizeof(app_root), "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--demo"))
            demo_mode = 1;
        else if (!strcmp(argv[i], "--manual-only"))
            manual_only_mode = 1;
        else if (!strcmp(argv[i], "--once"))
            once = 1;
        else if (!strcmp(argv[i], "--check-config"))
            check = 1;
        else if (!strcmp(argv[i], "--stay"))
            stay = 1;
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) {
            char *end;
            long value = strtol(argv[++i], &end, 10);
            if (*end || value < 1024 || value > 65535) {
                fprintf(stderr, "端口参数无效。\n");
                return 1;
            }
            listen_port = (int)value;
        } else {
            fprintf(stderr, "运行参数无效。\n");
            return 1;
        }
    }
    if (manual_only_mode && (demo_mode || once)) {
        fprintf(stderr, "仅手动取数模式不能与演示或单次批处理模式一起使用。\n");
        return 1;
    }
    char file[900];
    path_for(file, sizeof(file), "settings.json");
    char *settings_text = km_read_file(file, 32768);
    KMSettings settings;
    if (!settings_text || km_parse_settings(settings_text, &settings)) {
        free(settings_text);
        fprintf(stderr, "自选行情配置无效，请运行设备自检。\n");
        return 1;
    }
    free(settings_text);
    km_book_init(&book, &settings);
    book.manual_only = manual_only_mode;
    path_for(ca_path, sizeof(ca_path), "certs.pem");
    int key_valid = demo_mode ? 0 : read_key();
    if (load_calendar()) {
        fprintf(stderr, "交易日历未就绪，已停止联网取数。\n");
        return 1;
    }
    if (check) {
        if (key_valid || access(ca_path, R_OK)) {
            fprintf(stderr, "行情密钥或证书文件未就绪。\n");
            return 1;
        }
        printf("自选、显示、密钥、证书和交易日历配置检查通过。\n");
        return 0;
    }
    path_for(file, sizeof(file), "runtime");
    if (mkdir(file, 0700) && errno != EEXIST) {
        fprintf(stderr, "无法创建设备运行目录。\n");
        return 1;
    }
    path_for(file, sizeof(file), "runtime/cache.json");
    char *cache = km_read_file(file, 65536);
    if (cache && !demo_mode && km_cache_restore(&book, cache))
        fprintf(stderr, "保存的报价无效，正在等待权威行情。\n");
    free(cache);
    load_closing_ledger();
    if (demo_mode)
        seed_demo();
    else if (key_valid)
        km_mark_connection(&book, "unconfigured");
    else if (manual_only_mode)
        km_mark_connection(&book, "manual_only");
    if (curl_global_init(CURL_GLOBAL_DEFAULT)) {
        fprintf(stderr, "安全连接组件初始化失败。\n");
        return 1;
    }
    struct sigaction action = {0};
    action.sa_handler = stop_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    if (once) {
        if (key_valid) {
            fprintf(stderr, "行情密钥未配置。\n");
            return 1;
        }
        int failed = 0;
        KMMarket market = current_market();
        if (market.is_open) {
            for (int i = 0; i < settings.count && request_allowed(0, NULL); i++)
                failed += fetch_quote(settings.stocks[i].symbol, 0, NULL) != 0;
        } else {
            closing_round(&market);
            km_mark_connection(&book, "market_closed");
        }
        save_cache();
        cJSON *state = km_state_json(&book);
        char *text = cJSON_PrintUnformatted(state);
        cJSON_Delete(state);
        path_for(file, sizeof(file), "runtime/once-result.json");
        int result = text ? km_atomic_write(file, text) : -1;
        free(text);
        curl_global_cleanup();
        printf("行情联机检查已完成，结果已保存到本地。\n");
        return result || failed ? 1 : 0;
    }
    unsigned char random[32];
    if (random_bytes(random, sizeof(random))) {
        fprintf(stderr, "设备随机源不可用。\n");
        return 1;
    }
    for (int i = 0; i < 32; i++)
        snprintf(session_token + i * 2, 3, "%02x", random[i]);
    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0)
        return 1;
    int reuse = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)listen_port);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    if (bind(server, (struct sockaddr *)&address, sizeof(address)) || listen(server, 8)) {
        fprintf(stderr, "设备本地端口不可用，未启动第二个行情进程。\n");
        close(server);
        return 1;
    }
    pthread_t rest_thread, ws_thread;
    int rest_started = 0, ws_started = 0;
    if (!demo_mode && !key_valid) {
        rest_started = pthread_create(&rest_thread, NULL, snapshot_worker, NULL) == 0;
        if (!manual_only_mode)
            ws_started = pthread_create(&ws_thread, NULL, websocket_worker, NULL) == 0;
        if (!rest_started || (!manual_only_mode && !ws_started)) {
            atomic_store(&running, 0);
            fprintf(stderr, "设备行情线程启动失败。\n");
        }
    }
    printf(demo_mode          ? "已启动明确标注的示例模式。\n"
           : manual_only_mode ? "已启动仅手动取数的真实行情预览。\n"
                              : "设备本地行情服务已启动。\n");
    fflush(stdout);
    last_client_ms = km_monotonic_ms();
    int64_t last_save = km_monotonic_ms();
    while (atomic_load(&running)) {
        struct pollfd item = {server, POLLIN, 0};
        int ready = poll(&item, 1, 500);
        if (ready > 0 && (item.revents & POLLIN)) {
            int fd = accept(server, NULL, NULL);
            if (fd >= 0) {
                serve_client(fd);
                close(fd);
            }
        }
        if (!stay && km_monotonic_ms() - last_client_ms > 120000) {
            printf("界面已离开，正在停止行情服务。\n");
            atomic_store(&running, 0);
        }
        pthread_mutex_lock(&book.mutex);
        int dirty = book.dirty;
        pthread_mutex_unlock(&book.mutex);
        if (dirty && km_monotonic_ms() - last_save > 60000) {
            if (save_cache())
                fprintf(stderr, "报价保存失败，屏幕继续保留当前数据。\n");
            last_save = km_monotonic_ms();
        }
    }
    close(server);
    if (rest_started)
        pthread_join(rest_thread, NULL);
    if (ws_started)
        pthread_join(ws_thread, NULL);
    save_cache();
    curl_global_cleanup();
    memset(api_key, 0, sizeof(api_key));
    printf("行情已退出。\n");
    return 0;
}
