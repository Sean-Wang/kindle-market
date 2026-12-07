#define _POSIX_C_SOURCE 200809L
#include "core.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static int checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"交易时间断言失败，第 %d 项。\n",checks); abort(); } } while(0)
int main(int argc, char **argv) {
    setenv("TZ","EST5EDT,M3.2.0/2,M11.1.0/2",1); tzset();
    char *text=km_read_file(argc>1?argv[1]:"market-calendar.json",65536); KMCalendar calendar;
    CHECK(text && km_calendar_parse(text,&calendar)==0); free(text);
    text=km_read_file(argc>2?argv[2]:"test/market_cases.json",32768); cJSON *cases=text?cJSON_Parse(text):NULL; free(text); CHECK(cJSON_IsArray(cases));
    cJSON *row;
    cJSON_ArrayForEach(row,cases) {
        int64_t at=(int64_t)cJSON_GetObjectItem(row,"at")->valuedouble; KMMarket m; km_market_info(&calendar,at,&m);
        CHECK(m.known==cJSON_IsTrue(cJSON_GetObjectItem(row,"known")));
        CHECK(m.is_open==cJSON_IsTrue(cJSON_GetObjectItem(row,"open")));
        CHECK(m.closing_window==cJSON_IsTrue(cJSON_GetObjectItem(row,"closing")));
        cJSON *next=cJSON_GetObjectItem(row,"nextOpenAt"); if(next) CHECK(m.next_open_at==(int64_t)next->valuedouble);
        cJSON *phase=cJSON_GetObjectItem(row,"tradingPhase"); if(phase) CHECK(!strcmp(m.trading_phase,phase->valuestring));
        cJSON *day=cJSON_GetObjectItem(row,"tradingDay"); if(day) CHECK(!strcmp(m.trading_day,day->valuestring));
    }
    cJSON_Delete(cases);
    CHECK(km_regular_timestamp(&calendar,1796049000000LL));
    CHECK(!km_regular_timestamp(&calendar,1796048999999LL));
    CHECK(km_regular_timestamp(&calendar,1796072400000LL));
    CHECK(km_is_close_timestamp(&calendar,1796072400000LL));
    CHECK(!km_regular_timestamp(&calendar,1796072400001LL));
    CHECK(!km_regular_timestamp(&calendar,1796076000000LL));
    KMCalendar empty={0}; KMMarket m; km_market_info(&empty,1796049000000LL,&m); CHECK(!m.known&&!m.is_open);
    CHECK(km_calendar_parse("{}",&empty)<0);
    text=km_read_file(argc>1?argv[1]:"market-calendar.json",65536); cJSON *json=cJSON_Parse(text); free(text);
    cJSON_ReplaceItemInObject(json,"exchange",cJSON_CreateString("OTHER")); text=cJSON_PrintUnformatted(json); CHECK(km_calendar_parse(text,&empty)<0);free(text);cJSON_Delete(json);
    const char *invalid="{\"exchange\":\"US\",\"timezone\":\"America/New_York\",\"fetchedAt\":1796049000000,\"data\":[{\"atDate\":\"2026-02-30\",\"tradingHour\":\"\"}]}";
    CHECK(km_calendar_parse(invalid,&empty)<0);
    printf("交易日历与夏冬令时验证通过，共 %d 项断言。\n",checks); return 0;
}
