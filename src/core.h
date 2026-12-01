#ifndef KINDLE_MARKET_CORE_H
#define KINDLE_MARKET_CORE_H
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include "cJSON.h"
#include "market.h"
#define KM_MAX_STOCKS 30
#define KM_MAX_NAME 160
#define KM_BODY_LIMIT (1024 * 1024)
typedef struct {
    char symbol[16];
    char name[KM_MAX_NAME];
    double price, previous;
    int has_price, has_previous;
    int64_t quoted_at, received_at;
    char reference_day[11];
    char error[100];
} KMStock;
typedef struct {
    KMStock stocks[KM_MAX_STOCKS];
    int count, display_seconds, snapshot_seconds, page_size, grid;
} KMSettings;
typedef struct {
    pthread_mutex_t mutex;
    KMSettings settings;
    KMCalendar calendar;
    uint64_t external_requests;
    int closing_active;
    int manual_pending, manual_active, manual_total, manual_done, manual_failed, manual_save_failed;
    int64_t manual_finished_at;
    char connection[24];
    unsigned generation;
    uint64_t revision;
    int dirty, demo, manual_only;
} KMBook;
int km_parse_settings(const char *text, KMSettings *settings);
cJSON *km_settings_json(const KMSettings *settings);
int km_symbol_index(const KMSettings *settings, const char *symbol);
int km_apply_quote(KMStock *stock, const cJSON *quote, int64_t now);
int km_apply_trade(KMStock *stock, double price, int64_t timestamp, int64_t now);
int km_reference_valid(const KMStock *stock);
void km_day(int64_t timestamp, char output[11]);
void km_quote_time(int64_t timestamp, char output[64]);
int64_t km_now_ms(void);
int64_t km_monotonic_ms(void);
void km_book_init(KMBook *book, const KMSettings *settings);
void km_book_replace_settings(KMBook *book, const KMSettings *settings);
cJSON *km_state_json(KMBook *book);
cJSON *km_cache_json(KMBook *book);
int km_cache_restore(KMBook *book, const char *text);
char *km_read_file(const char *path, size_t maximum);
int km_atomic_write(const char *path, const char *text);
void km_mark_connection(KMBook *book, const char *status);
#endif
