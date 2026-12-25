#include "controller.hpp"
#include "sms.hpp"
#include <cassert>
#include <iostream>

int main(){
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
    assert(!decodeSms(prefix,from,msg));
    assert(!decodeSms("GG",from,msg));
    assert(!decodeSms("0040"+prefix.substr(4)+"000000000000000004D4E2940A",from,msg));
    std::cout<<"PASS: lifecycle, faults, profiles, owner, log, GSM7 and UCS2\n";
}
