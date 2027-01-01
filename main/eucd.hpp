#pragma once
#include "controller.hpp"
#include "faults.hpp"
#include "eco.hpp"
#include "wbus.hpp"
#include "web_policy.hpp"

namespace wbus {
inline string hex(int n) {
    char buf[5];
    snprintf(buf,sizeof buf,"0x%02X",unsigned(n)&255);
    return buf;
}
struct Reading {
    string mode="UNKNOWN",active="UNKNOWN",history="UNKNOWN";
    bool valid=false,locked=false,flame=false,aux=false,request=false;
    int phase=-1,step=-1,temp=0,mv=0,detector=0,components=0;
    int circulation=0,fan=0,doser=0,glow=0,preheat=0,ptc=0;
    int starts=-1,work=-1,operating=-1,parkStarts=-1,auxStarts=-1;
    int64_t end=0;
    bool running() const { return end || (valid && mode!="OFF"); }
    int left(int64_t t) const { return int(std::max<int64_t>(0,end-t)); }
    string state(int64_t t) const {
        if(!valid) return "UNKNOWN";
        return mode+" "+to_string(left(t))+"s "+to_string(temp)+"C "+to_string(mv)+
            "mV flame="+to_string(flame)+" aux="+to_string(aux)+" phase="+hex(phase)+
            (locked?" LOCKED":"")+" fault="+active;
    }
    bool idle() const {return valid && phase==4 && !components && !flame && !aux && !request &&
        !fan && !doser && !glow && !circulation && !end;}
};

template<class Port>
class Live {
public:
    static constexpr bool simulated=false;
    struct RealBox : Ownership {using Ownership::Ownership; Reading bus;};
    RealBox box;
    Snapshot data;
private:
    Port& port;
    Link<Port> link;
    Reading& b;
    int64_t watchingUntil=0;
    int64_t nextPoll=0,nextKeep=0,nextFaults=0,nextStats=0,lastRead=-60000;
    bool identified=false,unsafe=false;
    Bytes faults;
    bool lostFlame=false;
    // Telemetry reads can arrive between ticks. Keep the event baseline
    // separate so that a STATUS request cannot consume a flame transition.
    string prevMode="UNKNOWN",prevFault="UNKNOWN",prevHistory="UNKNOWN";
    bool prevFlame=false,prevAux=false,prevOwned=false;
    int64_t limit=0;
    int64_t sec() const {return port.ms()/1000;}
    void cancel() { b.end=0; nextKeep=0; }
    bool urgent() const {
        return b.end && (port.ms()+3000>=nextKeep || b.left(sec())<=3);
    }
    void unknown() {
        cancel();
        identified=false;
        b=Reading{};
        faults.clear();
        nextPoll=port.ms()+30000;
        nextFaults=nextStats=0;
    }
    bool connect() {
        if(identified && port.ms()-lastRead<15000) return true;
        identified=link.identify();
        if(!identified) unknown();
        return identified;
    }
    bool sample() {
        auto s=link.read(80,7), a=link.read(80,5), z=link.read(80,2);
        auto m=link.read(80,3), u=link.read(80,15), h=link.read(80,19);
        if(s.size()!=6 || a.size()!=8 || z.size()!=5 || m.size()!=1 ||
           u.size()!=5 || h.size()!=4 || a[3]>1) return false;
        b.phase=s[0]; b.step=s[1]; b.temp=a[0]-50; b.mv=word(a,1);
        b.flame=a[3]; b.detector=word(a,6); b.components=m[0];
        b.request=z[0]&1; b.aux=z[0]&16;
        b.glow=u[0]; b.doser=u[1]; b.fan=u[2]; b.circulation=u[4];
        b.ptc=word(h,0); b.preheat=word(h,2);
        b.locked=s[0]==0x15 || s[0]==0x28 || s[0]==0x29 || s[0]==0x54;
        bool cooling=s[0]<=3 || s[0]==14 || s[0]==26 || s[0]==0x45 ||
                     s[0]==0x47 || s[0]==0x48 || s[0]==0x60;
        b.mode=b.locked?"LOCKED":b.flame?"HEAT":cooling?"COOLING":
            s[0]==4&&!b.request&&!b.aux&&!b.components?"OFF":
            s[0]==0x20?"IDLE":b.aux?"AUX":b.request?"STARTING":"UNKNOWN";
        unsafe=s[2] || z[4] || z[2];
        if(unsafe || cooling || b.locked || b.aux || (!b.request && b.end) ||
           b.temp>=95 || b.mv<10500 || b.mv>15500) cancel();
        b.valid=true;
        lastRead=port.ms();
        return true;
    }
    bool refreshFaults() {
        auto list=link.read(86,1);
        if(list.empty() || list.size()!=1+2u*list[0]) return false;
        string active="NONE";
        for(unsigned j=0;j<list[0];++j) {
            if(b.end && port.ms()+1200>=nextKeep) return false;
            auto code=list[1+2*j];
            auto d=link.read(86,2,code);
            if(d.size()!=11 || d[0]!=code) return false;
            if(d[1]&2) {active=hex(code);break;}
        }
        faults=list;
        b.active=active;
        b.history=list[0]?hex(list[1]):"NONE";
        nextFaults=port.ms()+10000;
        if(active!="NONE") cancel();
        return true;
    }
    bool stats() {
        auto x=link.read(80,6),y=link.read(80,12);
        if(x.size()!=8 || y.size()!=6 || x[2]>59 || x[5]>59) return false;
        b.work=word(x,0)*60+x[2]; b.operating=word(x,3)*60+x[5]; b.starts=word(x,6);
        b.parkStarts=word(y,0); b.auxStarts=word(y,2);
        nextStats=port.ms()+60000;
        return true;
    }
    string fail() {
        unknown();
        return "ERR WBUS / PROFILE UNKNOWN";
    }
    string run(const string& cmd,bool sms) {
        auto op=cmd.substr(0,cmd.find(' '));
        if(cmd=="HELP" || cmd=="CAPS")
            return "START 1-30, STOP, EXTEND, STATUS, SENSORS, INFO, STATS, ERRORS, ERROR 1, CLEAR, LOG, PHONE, NET";
        if(cmd=="STOP") {
            cancel();
            if(!connect()) return fail();
            if(!link.stop()) { unknown(); return "ERR OFF UNCONFIRMED"; }
            nextPoll=0;
            b.mode="STOPPING";
            return "OFF ACK; CHECK STATUS";
        }
        if(op=="EXTEND") {
            auto arg=cmd.size()>7?cmd.substr(7):"";
            if(!digits(arg)||arg.size()>2||std::stoi(arg)==0) return "ERR MINUTES";
            int seconds=std::stoi(arg)*60;
            if(!b.end || sec()>=b.end || b.end+seconds>limit) return "ERR LIMIT";
            b.end+=seconds;
            return b.state(sec());
        }
        if(op=="START" && b.end) return "ERR BUSY";
        if(op!="START" && cmd!="CLEAR" && cmd!="INFO" && cmd!="ID" && cmd!="STATUS" &&
           cmd!="DIAG" && cmd!="ERRORS" && op!="ERROR" && cmd!="TEMP" && cmd!="VOLT" &&
           cmd!="STATS" && cmd!="SENSORS" && cmd!="POWER" && cmd!="ACTUATORS")
            return "ERR UNSUPPORTED";
        if((b.end && cmd=="CLEAR") || urgent())
            return cmd=="STATUS" ? b.state(sec()) : "ERR BUSY";
        if(!connect()) return fail();
        if(cmd=="INFO" || cmd=="ID") return "EUCD WBUS 3.3 9011042Q";
        if(!sample()) return fail();
        if(b.running()) nextPoll=std::min(nextPoll,port.ms()+2000);
        if(nextFaults<=port.ms() && cmd=="STATUS" && !refreshFaults()) return fail();
        if(op=="START" || cmd=="CLEAR") {
            if(!b.idle() || b.locked || unsafe) return "ERR BUSY OR LOCKED";
            if(!refreshFaults()) return fail();
            if(b.active!="NONE") return "ERR ACTIVE "+b.active;
            if(cmd=="CLEAR") {
                if(!faults[0]) return "EMPTY";
                if(!sample()) return fail();
                if(!b.idle() || unsafe) return "ERR BUSY";
                if(!link.clear()) {unknown();return "ERR CLEAR UNCONFIRMED";}
                if(!refreshFaults() || faults[0] || !refreshFaults() || faults[0])
                    return "ERR CLEAR UNCONFIRMED";
                return "OK CLEARED";
            }
            auto arg=cmd=="START"?"30":cmd.substr(6);
            if(!digits(arg)||arg.size()>2||std::stoi(arg)<1||std::stoi(arg)>30)
                return "ERR MINUTES 1-30";
            if(!sample()) return fail();
            if(!b.idle() || b.locked || unsafe) return "ERR BUSY OR LOCKED";
            if(b.temp>15 || b.mv<11500 || b.mv>15500) return "ERR CHECK TEMP/VOLT";
            if(!link.start()) {unknown();return "ERR START UNCONFIRMED";}
            b.end=sec()+60*std::stoi(arg);
            limit=sec()+1800;
            nextKeep=port.ms()+15000;
            b.mode="STARTING";
            nextPoll=port.ms()+1500;
            return "ON ACK; CHECK FLAME";
        }
        if(cmd=="STATS") {
            if(!stats()) return "ERR STATS";
            return "starts="+to_string(b.starts)+" work_min="+to_string(b.work)+
                " operating_min="+to_string(b.operating)+" park="+to_string(b.parkStarts)+" aux="+to_string(b.auxStarts);
        }
        if(cmd=="DIAG" || cmd=="ERRORS" || op=="ERROR") {
            if(!refreshFaults()) return fail();
            if(op!="ERROR") {
                string out="stored="+to_string(faults[0])+" active="+faults::describe(b.active,sms);
                for(size_t j=1;j<faults.size();j+=2){
                    auto item=" #"+to_string((j+1)/2)+" "+faults::describe(hex(faults[j]),sms);
                    auto more=" ... ERROR "+to_string((j+1)/2);
                    if(out.size()+item.size()+(j+2<faults.size()?14u:0u)>(sms?155u:900u)){
                        out+=more;
                        break;
                    }
                    out+=item;
                }
                return out;
            }
            auto arg=cmd.size()>6?cmd.substr(6):"";
            if(!digits(arg)||arg.size()>3||!std::stoi(arg)||std::stoi(arg)>faults[0]) return "ERR INDEX";
            auto code=faults[2*std::stoi(arg)-1];
            auto d=link.read(86,2,code);
            if(d.size()!=11||d[0]!=code) return fail();
            return faults::describe(hex(code),sms)+" flags="+hex(d[1])+" count="+to_string(d[2])+" state="+hex(d[3])+
                 " "+to_string(d[5]-50)+"C "+to_string(word(d,6))+"mV "+to_string(word(d,8))+"h"+to_string(d[10])+"m";
        }
        if(cmd=="SENSORS"||cmd=="POWER"||cmd=="ACTUATORS")
            return "flame="+to_string(b.flame)+" pump="+to_string(b.circulation/2)+"% fan="+to_string(b.fan/2)+
                "% glow="+to_string(b.glow/2)+"% doserRaw="+to_string(b.doser)+" detector="+to_string(b.detector)+"mOhm preheat="+to_string(b.preheat)+"W";
        return b.state(sec());
    }
public:
    explicit Live(Port& p,const string& owner):box(owner),port(p),link{p},b(box.bus){}
    int count() const {return faults.empty()?-1:faults[0];}
    void watch() {
        auto ms=port.ms();
        if(ms>=watchingUntil && !b.running()) nextPoll=0;
        watchingUntil=ms+6000;
    }
    int64_t age() const { return b.valid?port.ms()-lastRead:-1; }
    string codes() const {
        string out="[";
        for(size_t j=1;j<faults.size();j+=2) {
            if(j>1) out+=",";
            out+=to_string(faults[j]);
        }
        return out+"]";
    }
    string debug(const string& query) {
        auto body=console::diagnostic(query);
        if(body.empty()) return "ERR READ ONLY OR INVALID FRAME";
        if(urgent()) return "ERR BUSY";
        if(!connect()) return "ERR PROFILE UNKNOWN";
        auto tx=frame(0xf4,body);
        auto wire=port.exchange(tx);
        Bytes result;
        bool ok=decode(tx,wire,result);
        return string(ok?"OK":"ERR INVALID OR MISSING REPLY")+" TX "+console::dump(tx)+
               " WIRE "+console::dump(wire)+(ok?" DATA "+console::dump(result):"");
    }
    bool known() const {return identified;}
    void record(const string& what,int64_t t) {
        auto& e=data.events[data.seq%32];
        ++data.seq;
        string measured=b.valid ? " "+to_string(b.temp)+"C "+to_string(b.mv)+"mV" : "";
        snprintf(e,sizeof e,"#%u boot%u +%llds %.32s %s%s",unsigned(data.seq),
          unsigned(data.boot),(long long)t,what.c_str(),b.mode.c_str(),measured.c_str());
    }
    void restore(const Snapshot& saved) {
        data=saved; ++data.boot; record("BOOT",sec());
    }
    bool tick(int64_t) {
        const auto ms=port.ms();
        if(b.end && sec()>=b.end) {
            cancel();
            bool ack=link.stop();
            if(!ack) unknown(); else {b.mode="STOPPING";nextPoll=0;}
            record(ack?"AUTO STOP ACK":"AUTO STOP ERR",sec());
            return true;
        }
        if(b.end && ms>=nextKeep) {
            if(ms-nextKeep>3000 || ms-lastRead>5000 || !link.keep()) {
                unknown(); record("KEEP ERR",sec()); return true;
            }
            nextKeep+=15000;
        }
        if(ms<nextPoll) return false;
        if(!connect() || !sample()) unknown();
        else {
            if(ms>=nextFaults && !urgent() && !refreshFaults()) unknown();
            if(b.valid && ms>=nextStats && !urgent() && !stats()) nextStats=ms+30000;
            if(b.valid) nextPoll=ms+eco::pollMs(b.running(),ms<watchingUntil);
        }
        string event;
        if(!b.valid) {
            if(prevMode!="UNKNOWN" || prevOwned) event="WBUS ERR";
        }
        else if(prevOwned&&!b.end && b.mode!="COOLING") event="KEEP ENDED";
        else if(prevFlame&&!b.flame) {
            lostFlame=b.request && (b.phase==15 || b.phase==16);
            event=lostFlame?"FLAME LOST":"FLAME OFF";
        }
        else if(!prevFlame&&b.flame) {event=lostFlame?"FLAME RESTORED":"FLAME ON";lostFlame=false;}
        else if(prevAux!=b.aux) event=b.aux?"AUX ON":"AUX OFF";
        else if(prevMode!=b.mode || b.active!=prevFault || prevHistory!=b.history) event="AUTO "+b.active;
        prevMode=b.mode; prevFault=b.active; prevHistory=b.history;
        prevAux=b.aux; prevOwned=b.end!=0; prevFlame=b.flame;
        if(b.mode=="OFF" || !b.valid) lostFlame=false;
        if(event.empty()) return false;
        record(event,sec());
        return true;
    }
    template<class Save>
    string command(bool sms,const string& sender,string cmd,int64_t t,unsigned nonce,Save save,bool usb=false,bool web=false) {
        if(sms && (box.owner.empty() || sender!=box.owner)) return "";
        if(!commandText(cmd)) return "WBUS ERR FORMAT";
        cmd=upper(cmd);
        auto op=cmd.substr(0,cmd.find(' '));
        if(op=="LOG") {
            auto arg=cmd=="LOG"?"1":cmd.substr(4);
            if(!digits(arg)||arg.size()>2||!std::stoi(arg)||unsigned(std::stoi(arg))>std::min(unsigned(data.seq),32u))
                return "WBUS ERR INDEX";
            return string("WBUS ")+data.events[(data.seq-std::stoi(arg))%32];
        }
        bool priv=op=="PHONE"||op=="CONFIRM";
        string out=priv?box.change(sms,cmd,t,nonce,save):run(cmd,sms);
        if(priv || op=="START" || op=="STOP" || op=="EXTEND" || op=="CLEAR" || out.rfind("ERR",0)==0)
            record(string(web?"WEB ":usb?"USB ":sms?"SMS ":"MQTT ")+op+(out.rfind("ERR",0)==0?" ERR":" OK"),sec());
        return "WBUS "+out;
    }
};
}
