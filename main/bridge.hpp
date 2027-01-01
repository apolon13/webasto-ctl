#pragma once
// Only built into MOCK. One challenge per message, valid for five seconds.
#include "bridge_key.hpp"
#include "mbedtls/md.h"
extern "C" {
#include "mbedtls/constant_time.h"
}
static std::atomic<uint32_t> bridgeSeen{};
static bool bridging(){
    uint32_t last=bridgeSeen.load();
    return last && !ip && uint32_t(now())-last<20;
}
static string hex16(const uint8_t* bytes){
    constexpr char h[]="0123456789abcdef";
    string s;
    for(int i=0;i<16;++i){s+=h[bytes[i]>>4];s+=h[bytes[i]&15];}
    return s;
}
static void bridgeLine(const string& line){
    static string challenge;
    static int64_t expiry=0;
    if(ip || online) return;
    if(line=="BRIDGE"){
        uint8_t random[16];
        esp_fill_random(random,sizeof random);
        challenge=hex16(random);
        expiry=esp_timer_get_time()+5000000;
        printf("BRIDGE MOCK %s\n",challenge.c_str());
        return;
    }
    if(challenge.empty() || esp_timer_get_time()>=expiry || line.size()<35 ||
       line[0]!='@' || line[33]!=' ') return;
    auto body=line.substr(34);
    string data=challenge+" "+body;
    challenge.clear();
    uint8_t digest[32];
    if(!commandText(body) || mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
        reinterpret_cast<const uint8_t*>(bridgeKey),sizeof(bridgeKey)-1,
        reinterpret_cast<const uint8_t*>(data.data()),data.size(),digest) ||
        mbedtls_ct_memcmp(line.data()+1,hex16(digest).data(),32)) return;
    if(body=="HELLO"){printf("BRIDGE READY\n");return;}
    bool initial=!bridging();
    bridgeSeen=uint32_t(now());
    if(initial) refresh=true;
    if(body=="PING"){printf("BRIDGE READY\n");return;}
    Request request{MQTT,{},{}};
    strcpy(request.body,body.c_str());
    if(!submit(request)) printf("RELAY reply MOCK ERR BUSY\n");
}
