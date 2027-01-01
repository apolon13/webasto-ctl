#pragma once
#include "heater.hpp"
#include "wbus.hpp"

namespace console {
constexpr uint32_t duration=1800000;
inline uint32_t left(uint32_t start,uint32_t now) {
    uint32_t elapsed=now-start; // unsigned arithmetic also handles millis rollover
    return elapsed>=duration ? 0 : duration-elapsed;
}
inline bool allowed(const string& s,bool mock=false) {
    if(!commandText(s)) return false;
    if(mock){
        for(auto name:{"VENT","BOOST","UNLOCK","MOCK FAULT","MOCK LOW","MOCK FIX","MOCK COMBI",
                       "MOCK HEAT","MOCK UNKNOWN","TEST FAN","TEST GLOW","TEST PUMP","TEST DOSER"})
            if(s==name) return true;
        for(auto prefix:{"VENT ","BOOST "})
            if(s.rfind(prefix,0)==0 && digits(s.substr(string(prefix).size()))) return true;
    }
    for(auto name:{"START","STOP","CLEAR","STATUS","HELP","CAPS","NET","INFO","ID",
                   "TEMP","VOLT","STATS","SENSORS","POWER","ACTUATORS","ERRORS","DIAG","LOG"})
        if(s==name) return true;
    for(auto prefix:{"START ","EXTEND ","LOG ","ERROR "})
        if(s.rfind(prefix,0)==0 && digits(s.substr(string(prefix).size()))) return true;
    return false;
}
inline string dump(const wbus::Bytes& data) {
    string s;
    constexpr char digits[]="0123456789ABCDEF";
    for(auto b:data) {
        if(!s.empty()) s+=' ';
        s+=digits[b>>4];s+=digits[b&15];
    }
    return s;
}
// Raw reads cannot be used to inject writes, mode changes or extra frames.
inline wbus::Bytes diagnostic(const string& text) {
    if(text.size()>64) return {};
    wbus::Bytes body;
    int high=-1;
    for(char c:upper(text)) {
        if(c==' ' && high<0) continue;
        int n=(c>='0'&&c<='9')?c-'0':(c>='A'&&c<='F')?c-'A'+10:-1;
        if(n<0) return {};
        if(high<0) high=n;
        else {body.push_back((high<<4)|n);high=-1;}
    }
    if(high>=0 || body.size()<2) return {};
    if(body[0]==0xf4) {
        if(body.size()<5 || body[1]+2u!=body.size() || wbus::checksum(body)) return {};
        body=wbus::Bytes(body.begin()+2,body.end()-1);
    }
    auto g=body[0],i=body[1];
    if(body.size()==3 && g==0x56 && i==2) return body;
    if(body.size()!=2) return {};
    if((g==0x56&&i==1)||(g==0x53&&i==2)||(g==0x57&&i==1)) return body;
    if(g==0x51) for(int id:{1,2,3,4,5,7,9,10,11,12}) if(id==i) return body;
    if(g==0x50) for(int id:{2,3,5,6,7,10,11,12,15,17,18,19}) if(id==i) return body;
    return {};
}
}
