#pragma once
#include "dashboard.hpp"
#include "eucd.hpp"

// Static polymorphism keeps the physical UART out of the bench image.
// Both backends expose command, tick, debug, watch, age and codes.
namespace device {
struct Mock : Controller {
    using Controller::Controller;
    static constexpr bool simulated=true;
    void watch() {}
    int64_t age() const {return 0;}
    int count() const {return std::min(unsigned(data.faults),8u);}
    uint8_t code(unsigned j) const {
        return strstr(data.errors[(data.faults-1-j)%8],"LOW_VOLT")?0x84:0x02;
    }
    string codes() const {
        string s="[";
        for(int j=0;j<count();++j){
            if(j) s+=",";
            s+=to_string(code(j));
        }
        return s+"]";
    }
    string debug(const string& cmd) const {
        auto body=console::diagnostic(cmd);
        if(body.empty()) return "ERR INVALID";
        const auto& b=box.bus;
        wbus::Bytes value;
        if(body==wbus::Bytes{0x50,5})
            value={uint8_t(b.temp+50),uint8_t(b.mv>>8),uint8_t(b.mv),uint8_t(b.mode=="HEAT"),0,0,0,0};
        else if(body==wbus::Bytes{0x51,11}) value.assign(id.name.begin(),id.name.end());
        else if(body==wbus::Bytes{0x56,1}){
            value={uint8_t(count())};
            for(unsigned j=0;j<value[0];++j){
                value.push_back(code(j));value.push_back(1);
            }
        }else return "MOCK ERR NO SIMULATED REGISTER";
        auto tx=wbus::frame(0xf4,body);
        body[0]|=0x80;
        body.insert(body.end(),value.begin(),value.end());
        return "MOCK TX "+console::dump(tx)+" WIRE "+console::dump(tx)+" "+console::dump(wbus::frame(0x4f,body))+" DATA "+console::dump(value);
    }
};

struct Sample : wbus::Reading {
    string model;
    int profile=0,power=-1;
    bool owned=false;
};

inline Sample read(const Mock& c,int64_t t){
    Sample s;
    const auto& b=c.box.bus;
    s.model=c.id.name;
    s.profile=!c.id.writable?0:c.id.vent?1:2;
    s.valid=true;
    s.mode=b.mode;s.active=b.active;s.history=b.history;s.locked=b.locked;
    s.temp=b.temp;s.mv=b.mv;s.end=b.end;s.starts=b.starts;
    s.flame=b.mode=="HEAT";
    s.power=s.flame?5000:0;
    s.owned=b.running();s.request=b.running() && b.mode!="VENT";
    s.circulation=b.mode!="OFF" && b.mode!="VENT"?200:0;
    s.fan=b.mode!="OFF"?200:0;
    s.work=(b.total+(b.running()?t-b.since:0))/60;
    return s;
}
template<class Port>
Sample read(const wbus::Live<Port>& c,int64_t){
    Sample s;
    static_cast<wbus::Reading&>(s)=c.box.bus;
    s.model=c.known()?"EUCD":"UNKNOWN";
    s.profile=c.known()?3:0;
    s.owned=s.end!=0;
    return s;
}

template<class Backend>
string state(const Backend& c,int64_t t,int csq,int lte){
    const auto b=read(c,t);
    constexpr bool mock=Backend::simulated;
    auto flag=[](bool x){return x?"true":"false";};
    auto bit=[&](bool x){return b.valid?flag(x):"null";};
    auto num=[&](int n){return b.valid?to_string(n):string("null");};
    auto measured=[&](int n){return mock?string("null"):num(n);};
    char json[1024];
    int len=snprintf(json,sizeof json,
        R"({"mock":%s,"model":"%s","state":"%s","seconds":%d,"temp":%s,"mv":%s,"locked":%s,"fault":"%s","last":"%s","starts":%d,"seq":%u,"csq":%d,"lte":%d,"flame":%s,"power":%s,"modeid":%d,"faultid":%d,"recent":%d,"profile":%d,"eventid":%d,"errors":%d,"sim":%d,"valid":%s,"phase":%s,"step":%s,"aux":%s,"owned":%s,"detector":%s,"pump":%s,"fan":%s,"glow":%s,"doser":%s,"preheat":%s,"ptc":%s,"work":%d,"operating":%d,"parkStarts":%d,"auxStarts":%d,"components":%s,"request":%s})",
        flag(mock),b.model.c_str(),b.mode.c_str(),b.left(t),num(b.temp).c_str(),num(b.mv).c_str(),
        bit(b.locked),b.active.c_str(),b.history.c_str(),b.starts,unsigned(c.data.seq),csq,lte,
        bit(b.flame),mock?num(b.power).c_str():"null",dashboard::mode(b.mode),dashboard::fault(b.active),
        dashboard::fault(b.history),b.profile,dashboard::event(c.data.events[(c.data.seq-1)%32]),
        c.count(),int(mock),flag(b.valid),measured(b.phase).c_str(),measured(b.step).c_str(),bit(b.aux),
        flag(b.owned),measured(b.detector).c_str(),num(b.circulation/2).c_str(),num(b.fan/2).c_str(),
        measured(b.glow/2).c_str(),measured(b.doser).c_str(),measured(b.preheat).c_str(),measured(b.ptc).c_str(),
        b.work,b.operating,b.parkStarts,b.auxStarts,measured(b.components).c_str(),bit(b.request));
    return len<0 || len>=int(sizeof json)?string{}:string(json,len);
}
}
