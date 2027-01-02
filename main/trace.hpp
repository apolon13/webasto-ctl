#pragma once
#include "esp_log.h"
#include "esp_timer.h"
#include <cstdio>
#include <cstring>
#include <string>

namespace trace {
// Fixed-size RAM history. Never capture raw serial, command payloads or SMS bodies.
constexpr unsigned count=48, width=144;
static char lines[count][width];
static unsigned seq=0;
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t original;
static void append(const char *line){
    char row[width]={};
    snprintf(row,sizeof row,"%llu %.124s",(unsigned long long)(esp_timer_get_time()/1000),line);
    row[strcspn(row,"\r\n")]=0;
    portENTER_CRITICAL(&mux);
    memcpy(lines[seq++%count],row,width);
    portEXIT_CRITICAL(&mux);
}
static int capture(const char *fmt,va_list args){
    va_list copy;
    va_copy(copy,args);
    int rc=original(fmt,args);
    char out[192];
    vsnprintf(out,sizeof out,fmt,copy);
    va_end(copy);
    for(auto tag:{" BOX: "," LINK: "," ECO: "," OTA: "," WEB: "," MODEM: "," SMS: "}){
        auto start=strstr(out,tag);
        if(!start) continue;
        if(!strstr(start,"AT+") && !strstr(start,"SIM not ready") && !strstr(start,"model ")){
            start[strcspn(start,"\033")]=0;
            append(start+1);
        }
        break;
    }
    return rc;
}
static void begin(){
    original=esp_log_set_vprintf(capture);
}
static std::string read(){
    std::string data;
    data.reserve(count*width);
    portENTER_CRITICAL(&mux);
    unsigned end=seq;
    portEXIT_CRITICAL(&mux);
    for(unsigned i=end>count?end-count:0;i<end;i++){
        char row[width]={};
        portENTER_CRITICAL(&mux);
        if(seq-i<=count) memcpy(row,lines[i%count],width);
        portEXIT_CRITICAL(&mux);
        if(row[0]){data+=row;data+='\n';}
    }
    return data;
}
#ifdef CONFIG_WEB_REAL
static void wire(const char *dir,const uint8_t *bytes,size_t n){
    if(!n){append(dir);return;}
    while(n){
        char row[124];
        int pos=snprintf(row,sizeof row,"WBUS %s",dir);
        while(n && pos<119){pos+=snprintf(row+pos,4," %02X",*bytes++);--n;}
        append(row);
        dir="...";
    }
}
#endif
}
