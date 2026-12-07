#define _DARWIN_C_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#include "core.h"
#include <curl/curl.h>
#include <stdatomic.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>
static int64_t fake_now;
static _Atomic int performed;
static int stop_after_request;
static int64_t test_now(void);
static CURLcode test_perform(CURL *curl);
#define km_now_ms test_now
#define curl_easy_perform test_perform
#define main embedded_agent_main
#include "../src/agent.c"
#undef main
#undef curl_easy_perform
#undef km_now_ms
static int64_t test_now(void) { return fake_now; }
static CURLcode test_perform(CURL *curl) { (void)curl; atomic_fetch_add(&performed,1); if(stop_after_request) atomic_store(&running,0); return CURLE_COULDNT_CONNECT; }
static int manual_post(void) {
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets)) return 0;
    strcpy(session_token,"TEST_SESSION_ONLY");
    const char *request="POST /api/refresh HTTP/1.1\r\nHost: 127.0.0.1:8641\r\nX-Session-Token: TEST_SESSION_ONLY\r\nContent-Length: 2\r\n\r\n{}";
    write(sockets[0],request,strlen(request));
    serve_client(sockets[1]);
    char response[8192]={0};read(sockets[0],response,sizeof(response)-1);
    close(sockets[0]);close(sockets[1]);
    return strstr(response,"HTTP/1.1 200 ")!=NULL;
}
static int checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"取数门控断言失败，第 %d 项。\n",checks); abort(); } } while(0)
static void reset_at(int64_t at) { fake_now=at; atomic_store(&performed,0); atomic_store(&running,1); next_request_ms=cooldown_ms=0; stop_after_request=0; }
int main(int argc,char **argv) {
    setenv("TZ","EST5EDT,M3.2.0/2,M11.1.0/2",1);tzset();
    KMSettings settings={0};settings.count=1;strcpy(settings.stocks[0].symbol,"SMH");strcpy(settings.stocks[0].name,"半导体");settings.snapshot_seconds=300;
    km_book_init(&book,&settings);char *text=km_read_file(argc>1?argv[1]:"market-calendar.json",65536);CHECK(text&&km_calendar_parse(text,&book.calendar)==0);free(text);
    char temp[]="/tmp/kindle-gate-XXXXXX";CHECK(mkdtemp(temp)!=NULL);snprintf(app_root,sizeof(app_root),"%s",temp);char dir[900];path_for(dir,sizeof(dir),"runtime");CHECK(mkdir(dir,0700)==0);strcpy(api_key,"TEST_KEY_ONLY_0123456789");curl_global_init(CURL_GLOBAL_DEFAULT);
    reset_at(1796049000000LL);CHECK(transfer_progress(NULL,0,0,0,0)==0);
    reset_at(1796072400000LL);CHECK(transfer_progress(NULL,0,0,0,0)==1);
    RequestGate catchup={REQUEST_CLOSING,"2026-11-30"};CHECK(transfer_progress(&catchup,0,0,0,0)==1);
    reset_at(1796072430000LL);CHECK(transfer_progress(&catchup,0,0,0,0)==0);
    reset_at(1796073000000LL);CHECK(transfer_progress(&catchup,0,0,0,0)==1);
    reset_at(1796049000000LL);atomic_store(&running,0);CHECK(transfer_progress(NULL,0,0,0,0)==1);
    reset_at(1796048999000LL);CHECK(fetch_quote("SMH",0,NULL)<0);CHECK(atomic_load(&performed)==0);
    reset_at(1796072400000LL);CHECK(fetch_quote("SMH",0,NULL)<0);CHECK(atomic_load(&performed)==0);
    reset_at(1796076000000LL);CHECK(fetch_quote("SMH",0,NULL)<0);CHECK(atomic_load(&performed)==0);
    CHECK(fetch_calendar()<0);CHECK(atomic_load(&performed)==0);
    pthread_t rest,ws;CHECK(pthread_create(&rest,NULL,snapshot_worker,NULL)==0);CHECK(pthread_create(&ws,NULL,websocket_worker,NULL)==0);struct timespec wait={0,650000000};nanosleep(&wait,NULL);atomic_store(&running,0);pthread_join(rest,NULL);pthread_join(ws,NULL);CHECK(atomic_load(&performed)==0);
    reset_at(1796049000000LL);fetch_quote("SMH",0,NULL);CHECK(atomic_load(&performed)==1);
    reset_at(1796049000000LL);stop_after_request=1;websocket_worker(NULL);CHECK(atomic_load(&performed)==1);
    reset_at(1796072430000LL);KMMarket market=current_market();CHECK(market.closing_window);closing_round(&market);CHECK(atomic_load(&performed)==1);CHECK(closing_ledger.count==1);
    closing_round(&market);CHECK(atomic_load(&performed)==1);
    memset(&closing_ledger,0,sizeof(closing_ledger));load_closing_ledger();CHECK(closing_ledger_ok&&closing_ledger.count==1);closing_round(&market);CHECK(atomic_load(&performed)==1);
    reset_at(1796073000000LL);market=current_market();closing_round(&market);CHECK(atomic_load(&performed)==0);
    reset_at(1796050800000LL);consume_message("{\"type\":\"trade\",\"data\":[{\"s\":\"SMH\",\"p\":453.84,\"t\":1796048999000}]}",sizeof("{\"type\":\"trade\",\"data\":[{\"s\":\"SMH\",\"p\":453.84,\"t\":1796048999000}]}")-1);CHECK(!book.settings.stocks[0].has_price);
    const char *regular="{\"type\":\"trade\",\"data\":[{\"s\":\"SMH\",\"p\":449.22,\"t\":1796050800000}]}";consume_message(regular,strlen(regular));CHECK(book.settings.stocks[0].price==449.22);
    reset_at(1796076000000LL);const char *post="{\"type\":\"trade\",\"data\":[{\"s\":\"SMH\",\"p\":453.84,\"t\":1796076000000}]}";consume_message(post,strlen(post));CHECK(book.settings.stocks[0].price==449.22);
    cJSON *quote=cJSON_Parse("{\"c\":449.22,\"pc\":440.06,\"t\":1796072400}");CHECK(apply_snapshot("SMH",quote)==0);cJSON_Delete(quote);
    quote=cJSON_Parse("{\"c\":453.84,\"pc\":440.06,\"t\":1796076000}");CHECK(apply_snapshot("SMH",quote)<0);cJSON_Delete(quote);CHECK(book.settings.stocks[0].price==449.22);
    CHECK(save_cache()==0);char cached_file[900];path_for(cached_file,sizeof(cached_file),"runtime/cache.json");char *cached=km_read_file(cached_file,65536);CHECK(cached!=NULL);cJSON *cache_json=cJSON_Parse(cached);free(cached);CHECK(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(cache_json,"rows"),0),"price")->valuedouble==449.22);cJSON_Delete(cache_json);
    char ledger[900];path_for(ledger,sizeof(ledger),"runtime/closing-ledger.json");CHECK(km_atomic_write(ledger,"invalid")==0);load_closing_ledger();CHECK(!closing_ledger_ok);reset_at(1796072430000LL);market=current_market();closing_round(&market);CHECK(atomic_load(&performed)==0);
    reset_at(1796076000000LL);
    RequestGate manual={REQUEST_MANUAL,""};
    CHECK(transfer_progress(&manual,0,0,0,0)==1);
    CHECK(fetch_quote("SMH",REQUEST_MANUAL,NULL)<0&&atomic_load(&performed)==0);
    CHECK(manual_post());CHECK(book.manual_pending&&!book.manual_active);
    CHECK(manual_post());CHECK(book.manual_pending&&atomic_load(&performed)==0);
    manual_round();CHECK(atomic_load(&performed)==1);
    CHECK(!book.manual_pending&&!book.manual_active&&book.manual_done==1&&book.manual_failed==1&&book.manual_finished_at==fake_now);
    CHECK(transfer_progress(&manual,0,0,0,0)==1);
    manual_round();CHECK(atomic_load(&performed)==1);
    CHECK(manual_post());manual_round();CHECK(atomic_load(&performed)==2);
    reset_at(1796076000000LL);book.manual_active=1;CHECK(transfer_progress(&manual,0,0,0,0)==0);book.manual_active=0;
    cooldown_ms=km_monotonic_ms()+60000;CHECK(!manual_post());CHECK(!book.manual_pending);cooldown_ms=0;
    reset_at(1796049000000LL);manual_only_mode=1;
    CHECK(pthread_create(&rest,NULL,snapshot_worker,NULL)==0);nanosleep(&wait,NULL);atomic_store(&running,0);pthread_join(rest,NULL);CHECK(atomic_load(&performed)==0);manual_only_mode=0;
    reset_at(1796612400000LL);market=current_market();CHECK(!strcmp(market.trading_phase,"overnight"));CHECK(!market.is_open);CHECK(!request_allowed(REQUEST_REGULAR,NULL));CHECK(fetch_quote("SMH",REQUEST_REGULAR,NULL)<0&&atomic_load(&performed)==0);
    reset_at(1796691600000LL);market=current_market();CHECK(!strcmp(market.trading_phase,"maintenance"));CHECK(!request_allowed(REQUEST_REGULAR,NULL));
    reset_at(1796653800000LL);market=current_market();CHECK(!strcmp(market.trading_phase,"regular"));CHECK(request_allowed(REQUEST_REGULAR,NULL));
    unlink(ledger);unlink(cached_file);rmdir(dir);rmdir(temp);pthread_mutex_destroy(&book.mutex);curl_global_cleanup();printf("常规取数与23小时市场时钟分离、手动取数及收盘去重验证通过，共 %d 项断言。\n",checks);return 0;
}
