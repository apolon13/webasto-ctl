#pragma once
#include "heater.hpp"
#include <vector>

// Single SMS-DELIVER, international sender, no concatenation or binary data.
inline bool decodeSms(const string& hex,string& sender,string& text) {
    sender.clear(); text.clear();
    if(hex.size()>512 || hex.size()%2 || hex.empty() ||
       hex.find_first_not_of("0123456789ABCDEFabcdef")!=string::npos) return false;
    std::vector<unsigned> p;
    for(size_t j=0;j<hex.size();j+=2) p.push_back(std::stoul(hex.substr(j,2),nullptr,16));
    size_t i=p[0]+1;
    if(i+3>p.size() || (p[i++]&0x43)) return false;
    unsigned len=p[i++];
    if(p[i++]!=0x91 || len<8 || len>15 || i+(len+1)/2+10>p.size()) return false;
    sender="+";
    for(unsigned j=0;j<len;j++){
        unsigned digit=(p[i+j/2]>>(4*(j%2)))&15;
        if(digit>9) return false;
        sender+=char('0'+digit);
    }
    i+=(len+1)/2;
    if(p[i++]!=0) return false;
    unsigned dcs=p[i++];
    i+=7;
    unsigned count=p[i++];
    if(dcs==0){
        if(count>64 || i+(count*7+7)/8!=p.size()) return false;
        for(unsigned j=0;j<count;j++){
            size_t k=i+j*7/8;
            unsigned v=p[k]+(k+1<p.size()?p[k+1]*256:0);
            text+=char((v>>(j*7%8))&127);
        }
    } else if(dcs==8 && count%2==0 && i+count==p.size()){
        for(;i<p.size();i+=2){
            unsigned cp=p[i]*256+p[i+1];
            if(cp>=0x430 && cp<=0x44f) cp-=32;
            if(cp<128) text+=char(cp);
            else if(cp>=0x410 && cp<=0x42f) {
                text+=char(0xc0|(cp>>6)); text+=char(0x80|(cp&63));
            } else return false;
        }
        auto pos=text.find(' ');
        string verb=text.substr(0,pos);
        for(auto pair: {std::pair{"ПУСК","START"},{"СТАРТ","START"},{"СТОП","STOP"},
            {"СТАТУС","STATUS"},{"ПРОДЛИТЬ","EXTEND"},{"ОШИБКИ","ERRORS"},
            {"ВЕНТ","VENT"},{"ПОМОЩЬ","HELP"},{"ТЕМП","TEMP"},{"НОМЕР","PHONE"},
            {"ПОДТВЕРДИТЬ","CONFIRM"},{"СНЯТЬ","UNLOCK"},{"ОЧИСТИТЬ","CLEAR"}})
            if(verb==pair.first) text.replace(0,verb.size(),pair.second);
    } else return false;
    return phone(sender) && commandText(text);
}
