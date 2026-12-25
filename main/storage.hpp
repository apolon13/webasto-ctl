#pragma once
#include <string>
#include <cstdio>
#include <cstring>

namespace sms_store {
constexpr char select[] = "AT+CPMS=\"ME\",\"ME\",\"ME\"";
inline bool verified(const std::string& response){
    int a,b,c,d,e,f;
    return sscanf(response.c_str(),"+CPMS: \"ME\",%d,%d,\"ME\",%d,%d,\"ME\",%d,%d",
                  &a,&b,&c,&d,&e,&f)==6 && b>0 && d>0 && f>0;
}
struct Slot {
    int index=0;
    char pdu[513]{};
};
inline std::string extract(const std::string& raw,int status){
    auto start=raw.find("+CMGR: "+std::to_string(status)+",");
    if(start==std::string::npos) return {};
    start=raw.find("\r\n",start);
    if(start==std::string::npos) return {};
    start+=2;
    auto end=raw.find("\r\n",start);
    if(end==std::string::npos || end-start>512) return {};
    auto hex=raw.substr(start,end-start);
    if(hex.size()%2 || hex.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos) return {};
    return hex;
}
// Recheck the selected store and the full PDU before deleting a reused slot.
template<class Query,class Execute>
bool cleanup(const Slot& slot,bool submitted,Query query,Execute execute){
    if(!submitted || slot.index<0 || !slot.pdu[0] || !verified(query("AT+CPMS?"))) return false;
    auto id=std::to_string(slot.index);
    if(extract(query("AT+CMGR="+id),1)!=slot.pdu) return false;
    return execute("AT+CMGD="+id+",0");
}
}
