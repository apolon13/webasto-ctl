#include "eucd.hpp"
#include <cassert>
#include <iostream>
#include <sstream>
using namespace wbus;

Bytes bytes(const string& s) {
    Bytes out;
    assert(s.size()%2==0);
    for(size_t i=0;i<s.size();i+=2) out.push_back(std::stoi(s.substr(i,2),nullptr,16));
    return out;
}
struct Fake {
    int64_t t=0;
    int on=0,keep=0,off=0,clear=0;
    bool match=true,heating=false,flame=false,aux=false,fail=false,damaged=false;
    int fault=0,temperature=0,mv=12490,phase=4;
    int64_t ms() const {return t;}
    bool wake() {return true;}
    Bytes exchange(Bytes tx) {
        Bytes r=tx;
        auto raw=[&](string h){auto d=bytes(h);r.insert(r.end(),d.begin(),d.end());return r;};
        if(tx==bytes("240320fff8")) {on++;heating=true;phase=33;return raw("4203a0ff1e");}
        if(tx==bytes("240444200044")) {keep++;return fail?r:raw("4203c40085");}
        if(tx==bytes("24021036")) {off++;heating=flame=false;phase=0;return raw("420290d0");}
        if(tx==bytes("f4035603a2")) {clear++;fault=0;return raw("4f03d60399");}
        if(tx==bytes("f403510aac")) return raw("4f04d10a33a3");
        if(tx==bytes("f403510bad")) return raw("4f0bd10b455543442020202089");
        if(tx==bytes("f4035101a7")) return match?raw("4f08d10109011042519c"):r;
        if(tx==bytes("f403510caa")) return raw("4f0ad10c313cc0e33f800009");
        if(tx==bytes("f4035601a0")) return fault?raw("4f08d601028301030112"):raw("4f04d601009c");
        if(tx==bytes("f404560203a7")) return raw("4f0ed60203010b110b5c2ed626031f18");
        if(tx==bytes("f40456028327") && fault==1) return raw("4f0ed60283010410216a2f6c26011f33");
        if(tx==bytes("f40456028327")) return raw("4f0ed60283030410216a2f6c26011f31");
        assert(tx[0]==244 && tx[2]==80);
        if(damaged) return r;
        if(tx[3]==2) return raw(aux?"4f08d0025404000000c5":heating?"4f08d0024504000000d4":"4f08d002000000000095");
        if(tx[3]==3) return raw(heating?"4f04d0030991":"4f04d0030098");
        if(tx[3]==15) return raw(heating?"4f08d00f00008e00c8de":"4f08d00f000000000098");
        if(tx[3]==19) return raw("4f07d0130b08000088");
        if(tx[3]==6) return raw("4f0bd00602471e260621498100");
        if(tx[3]==12) return raw("4f09d00c05f00ceaffff89");
        assert(tx[3]==7 || tx[3]==5);
        auto reply=tx[3]==7?frame(79,{208,7,uint8_t(phase),0,0,0,0,0}):
            frame(79,{208,5,uint8_t(temperature+50),uint8_t(mv>>8),uint8_t(mv),uint8_t(flame),0,0,1,1});
        r.insert(r.end(),reply.begin(),reply.end());
        return r;
    }
};
int main(int argc,char**) {
    if(argc>1) {
        string line;int good=0,bad=0;
        while(std::getline(std::cin,line)){
            std::istringstream input(line);
            string t,q,r;
            if(!(input>>t>>q>>r) || (q.substr(0,2)!="24" && q.substr(0,2)!="f4"))continue;
            Bytes result;
            if(decode(bytes(q),bytes(r),result))++good;else ++bad;
        }
        std::cout<<"Replay accepted "<<good<<", rejected "<<bad<<"\n";
        return !good;
    }
    Bytes reply;
    auto q=bytes("240444200044");
    for(auto raw:{"240444200044","2404442000444203c40084","2404442000444203c400","2404442000444f03c40088"})
        assert(!decode(q,bytes(raw),reply));
    assert(eco::standby(30,30,true,false));
    assert(!eco::standby(29,30,true,false));
    assert(!eco::standby(31,30,true,true));
    assert(!eco::standby(31,30,false,false));
    assert(eco::reportSec(true,false)==600 && eco::reportSec(false,false)==15);
    assert(eco::pollMs(true,false)==2000 && eco::pollMs(false,true)==3000);
    assert(eco::pollMs(false,false)==120000);
    // A remote start can occur between polls. A direct query must bypass
    // the idle timer and immediately restore active sampling.
    {
        Fake remote;
        Live<Fake> idle(remote,"");
        idle.restore({});
        idle.tick(0);
        assert(idle.box.bus.mode=="OFF");
        remote.t=60000;
        remote.flame=true; remote.phase=6;
        idle.tick(60);
        assert(idle.box.bus.mode=="OFF" && idle.age()==60000);
        auto status=idle.command(false,"","STATUS",60,0,[](string){return false;});
        assert(status.find("HEAT")!=string::npos && idle.age()==0);
        remote.t+=2000;
        idle.tick(62);
        assert(idle.age()==0);
    }
    {
        Fake remote;
        Live<Fake> idle(remote,"");
        idle.restore({});
        idle.tick(0);
        remote.t=120000;
        remote.flame=true; remote.phase=6;
        idle.tick(120);
        assert(idle.box.bus.mode=="HEAT");
    }
    Fake bus;
    Live<Fake> c(bus,"+15551234567");
    c.restore({});
    auto cmd=[&](string s){return c.command(false,"",s,bus.t/1000,1,[](string){return true;});};
    auto tick=[&](int seconds){for(int i=0;i<seconds;++i){bus.t+=1000;c.tick(bus.t/1000);}};
    assert(c.command(true,"+1999","start",0,1,[](string){return true;}).empty());
    bus.match=false;
    assert(cmd("START").find("UNKNOWN")!=string::npos);
    bus.match=true;
    assert(c.debug("50 05").find("OK TX F4 03 50 05") == 0);
    assert(c.debug("f4035601a0").find("4F 04 D6 01 00 9C")!=string::npos);
    for(auto raw:{"24 03 20 FF F8","56 03","F4 03 56 03 A2","50 05 56 03","F4035601FF","510","F4035601A0FF"})
        assert(c.debug(raw).find("ERR")==0);
    assert(!bus.on && !bus.clear);
    assert(console::left(20,20)==1800000 && console::left(0,1799999)==1);
    assert(!console::left(20,1800020) && !console::left(20,1800021));
    assert(console::left(UINT32_MAX-10,9)==1799980);
    for(auto action:{"WEB ON","WEB STATUS","WEB OFF","PHONE","CONFIRM 123456","MOCK FAULT","TEST FAN","UNLOCK","BOOST 5"})
        assert(!console::allowed(action));
    assert(console::allowed("TEST FAN",true) && console::allowed("START 1") && console::allowed("STOP"));
    bus.temperature=16;cmd("START");bus.temperature=0;
    bus.mv=11000;cmd("START");bus.mv=12490;
    bus.fault=2;cmd("START");cmd("CLEAR");assert(!bus.clear);
    bus.fault=1;
    assert(cmd("ERROR 1").find("0x83 (Потеря пламени)")!=string::npos);
    assert(cmd("ERRORS").find("#2 0x03 (Потеря пламени)")!=string::npos);
    auto sms=c.command(true,"+15551234567","errors",0,1,[](string){return false;});
    assert(sms.find("0x83 (Flame lost)")!=string::npos && sms.size()<=160);
    assert(faults::annotate("phase=0x03 fault=0x84",true)=="phase=0x03 fault=0x84 (Low voltage)");
    assert(faults::annotate("MOCK LOW_VOLT",false)=="MOCK LOW_VOLT (Низкое напряжение)");
    assert(faults::describe("0xFF",true)=="0xFF (unknown code)");
    assert(cmd("ERROR 2").find("11990mV")!=string::npos);
    assert(cmd("CLEAR")=="WBUS OK CLEARED" && bus.clear==1);
    assert(cmd("STATS").find("park=1520")!=string::npos);
    for(auto s:{"START 31","START 0","START X","VENT","BOOST","TEST PUMP","UNLOCK","MOCK FIX"})cmd(s);
    assert(!bus.on);
    assert(cmd("start 15")=="WBUS ON ACK; CHECK FLAME");
    cmd("START 20");cmd("CLEAR");assert(bus.on==1 && bus.clear==1);
    tick(15);assert(bus.keep==1 && !c.box.bus.flame);
    bus.flame=true;bus.phase=6;tick(200);assert(c.box.bus.mode=="HEAT");
    bus.flame=false;bus.phase=15;tick(46);bus.phase=46;tick(45);
    bus.flame=true;bus.phase=6;tick(144);
    assert(bus.keep==30 && bus.on==1 && c.box.bus.mode=="HEAT");
    assert(cmd("EXTEND 16")=="WBUS ERR LIMIT");
    cmd("EXTEND 5");assert(c.box.bus.end==1200);
    cmd("STOP");tick(30);
    assert(bus.off==1 && bus.keep==30 && c.box.bus.mode=="COOLING");
    bus.aux=true;bus.phase=46;tick(20);
    assert(c.box.bus.aux && !c.box.bus.end && bus.keep==30);
    bus.aux=false;bus.phase=4;cmd("START 1");tick(61);assert(bus.off==2);
    bus.phase=4;cmd("START 2");bus.fail=true;tick(16);
    assert(!c.box.bus.valid && !c.box.bus.end);
    int k=bus.keep;tick(65);assert(bus.keep==k);
    bus.heating=false;bus.phase=4;cmd("START 1");bus.damaged=true;tick(4);
    assert(!c.box.bus.valid && !c.box.bus.end);
    std::cout<<"PASS EUCD, timing, faults, loss of flame, STOP and communication failures\n";
}
