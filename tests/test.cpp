#include "storage.hpp"
#include "controller.hpp"
#include "dashboard.hpp"
#include "sms.hpp"
#include <cassert>
#include <iostream>

int main(){
    assert(dashboard::mode("HEAT")==2 && dashboard::mode("other")==5);
    assert(dashboard::fault("NONE")==0 && dashboard::fault("other")==3);
    assert(dashboard::event("#9 boot1 +30s MQTT START 15 OK STARTING")==1);
    assert(dashboard::event("#9 boot1 +30s MQTT START 15 ERR OFF")==8);
    sms_store::Slot slot{7,"AABB"};
    string stores="+CPMS: \"ME\",1,180,\"ME\",1,180,\"ME\",1,180";
    string raw="\r\n+CMGR: 1,,2\r\nAABB\r\n\r\nOK\r\n";
    auto query=[&](string cmd){
        if(cmd=="AT+CPMS?") return stores;
        assert(cmd=="AT+CMGR=7");
        return raw;
    };
    int deletes=0;
    auto erase=[&](string cmd){assert(cmd=="AT+CMGD=7,0");++deletes;return true;};
    assert(sms_store::cleanup(slot,true,query,erase));
    assert(!sms_store::cleanup(slot,false,query,erase));
    raw.replace(raw.find("AABB"),4,"CCCC");
    assert(!sms_store::cleanup(slot,true,query,erase));
    raw.replace(raw.find("CCCC"),4,"AABB");
    raw.replace(raw.find("1,"),1,"0");
    assert(!sms_store::cleanup(slot,true,query,erase));
    assert(sms_store::extract(raw,0)=="AABB");
    raw.replace(raw.find("0,"),1,"1");
    stores.replace(stores.find("ME"),2,"SM");
    assert(!sms_store::cleanup(slot,true,query,erase));
    assert(deletes==1);
    const string a="+15551234567", b="+15559876543";
    Controller c(a);
    c.restore({});
    string number=a;
    int64_t t=0;
    auto run=[&](string cmd,string from=""){
        return c.command(!from.empty(),from,cmd,t,123456,[&](string s){number=s;return true;});
    };
    assert(run("START 20",b).empty());
    assert(run("start 0").find("ERR")!=string::npos);
    assert(run("start 20",a).find("STARTING")!=string::npos);
    assert(run("START").find("BUSY")!=string::npos);
    t=20;
    assert(run("STATUS").find("HEAT")!=string::npos);
    assert(run("EXTEND 41").find("LIMIT")!=string::npos);
    run("EXTEND 10"); assert(c.box.bus.end==1800);
    run("MOCK LOW");
    assert(run("UNLOCK").find("UNSAFE")!=string::npos);
    assert(run("ERROR 1").find("LOW_VOLT")!=string::npos);
    run("MOCK FIX"); run("STOP");
    assert(run("CLEAR").find("UNSAFE")!=string::npos);
    t=81;
    run("CLEAR");
    assert(run("ERROR 1")=="MOCK NO ENTRY");
    assert(run("START").find("LOCKED")!=string::npos);
    run("UNLOCK");
    run("MOCK UNKNOWN");
    assert(run("START").find("UNKNOWN")!=string::npos);
    run("MOCK HEAT");
    assert(run("VENT").find("UNSUPPORTED")!=string::npos);
    run("MOCK COMBI"); run("VENT 1");
    t+=60; assert(run("STATUS").find("COOLING")!=string::npos);
    t+=60; assert(run("STATUS").find("OFF")!=string::npos);
    assert(run("PHONE "+b).find("SMS ONLY")!=string::npos);
    run("PHONE "+b,a);
    assert(run("CONFIRM 223456",b).empty());
    t+=300;
    run("CONFIRM 223456",a);assert(number==a);
    run("PHONE "+b,a);run("CONFIRM 223456",a);
    assert(number==b && run("START",a).empty());
    assert(run("LOG").find("223456")==string::npos);
    run("MOCK FAULT");
    Controller reboot(b);
    reboot.restore(c.data);
    assert(reboot.box.bus.locked && reboot.data.faults==1);
    for(int i=0;i<36;i++)run("STOP");
    assert(run("LOG 32").find('#')!=string::npos && run("LOG 33")=="MOCK NO ENTRY");
    string from,msg;
    string prefix="00000B915155214365F700";
    assert(decodeSms(prefix+"000000000000000004D4E2940A",from,msg) && msg=="TEST" && from==a);
    assert(decodeSms(prefix+"08000000000000000804410442043E043F",from,msg)&&msg=="STOP");
    // Mixed-case messages through the PDU decoder and SMS dispatcher.
    Controller sms(a);
    sms.restore({});
    auto deliver=[&](string payload){
        assert(decodeSms(prefix+payload,from,msg));
        return sms.command(true,from,msg,0,123456,[](string){return false;});
    };
    string gsm="0000000000000000", ucs="0800000000000000";
    assert(deliver(gsm+"06736a985a9f02")=="MOCK OK OFF 0s 5C 12600mV fault=NONE"); // sTaTuS
    assert(deliver(ucs+"0C044104220430042204430421")==deliver(gsm+"06736a985a9f02")); // сТаТуС
    assert(deliver(ucs+"1004210442041004400422002000330030").find("STARTING 1800s")!=string::npos); // СтАрТ 30
    assert(deliver(ucs+"14043f0420043e0414043b04180442042c00200035").find("2100s")!=string::npos); // пРоДлИтЬ 5
    assert(deliver(gsm+"0473ea1b0a").find("COOLING")!=string::npos); // sToP
    assert(deliver(ucs+"0A041d043e041c04350420")=="MOCK OWNER "+a); // НоМеР
    assert(!decodeSms(prefix,from,msg));
    assert(!decodeSms("GG",from,msg));
    assert(!decodeSms("0040"+prefix.substr(4)+"000000000000000004D4E2940A",from,msg));
    std::cout<<"PASS: lifecycle, faults, profiles, owner, log, GSM7 and UCS2\n";
}
