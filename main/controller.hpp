#pragma once
#include "heater.hpp"
#include <cstring>
#include "discovery.hpp"

// Fixed-size versioned snapshot. Keep secrets out of journal and MQTT.
struct Snapshot {
    uint32_t seq=0, boot=0, starts=0, faults=0;
    int64_t runtime=0;
    char events[32][92]{}, errors[8][72]{};
    char active[24]="NONE", history[24]="NONE";
    bool locked=false;
};
struct Controller {
    Identity id;
    Box box;
    Snapshot data;
    string previous;
    explicit Controller(const string& owner):box(owner){ id.simulate("SIM-COMBI"); }
    void restore(const Snapshot& s){
        data=s; ++data.boot;
        auto& b=box.bus;
        b.locked=data.locked;
        b.active=data.active; b.history=data.history;
        if(b.active=="LOW_VOLT") b.mv=10800;
        b.starts=data.starts; b.total=data.runtime;
        record("BOOT",0);
    }
    void record(string event,int64_t t){
        auto& b=box.bus;
        data.starts=b.starts;
        data.runtime=b.total+(b.running()?t-b.since:0);
        data.locked=b.locked;
        if(b.active!="NONE" && b.active!=data.active){
            auto& e=data.errors[data.faults++%8];
            snprintf(e,sizeof e,"boot%u +%llds %s %dC %dmV %s",unsigned(data.boot),
                (long long)t,b.active.c_str(),b.temp,b.mv,b.mode.c_str());
        }
        snprintf(data.active,sizeof data.active,"%s",b.active.c_str());
        snprintf(data.history,sizeof data.history,"%s",b.history.c_str());
        auto& line=data.events[data.seq%32];
        ++data.seq;
        snprintf(line,sizeof line,"#%u boot%u +%llds %.32s %s %dC %dmV",
            unsigned(data.seq),unsigned(data.boot),(long long)t,event.c_str(),b.mode.c_str(),b.temp,b.mv);
        previous=b.mode;
    }
    bool tick(int64_t t){
        box.bus.tick(t);
        if(previous==box.bus.mode) return false;
        record("AUTO",t); return true;
    }
    template<typename Save>
    string command(bool sms,string sender,string cmd,int64_t t,unsigned nonce,Save save,bool usb=false,bool web=false){
        string source=web?"WEB ":usb?"USB ":(sms?"SMS ":"MQTT ");
        if(sms && sender!=box.owner) return "";
        cmd=upper(cmd);
        tick(t);
        if(cmd=="LOG" || cmd.rfind("LOG ",0)==0 || cmd.rfind("ERROR ",0)==0){
            bool log=cmd[0]=='L';
            string n=cmd=="LOG"?"1":cmd.substr(cmd.find(' ')+1);
            if(!digits(n)||n.size()>2) return "MOCK ERR INDEX";
            unsigned i=std::stoi(n), count=log?data.seq:data.faults, cap=log?32:8;
            if(!i || i>std::min(count,cap)) return "MOCK NO ENTRY";
            return string("MOCK ")+(log?data.events[(count-i)%cap]:data.errors[(count-i)%cap]);
        }
        auto& b=box.bus;
        string verb=cmd.substr(0,cmd.find(' '));
        if(cmd=="MOCK COMBI"||cmd=="MOCK HEAT"||cmd=="MOCK UNKNOWN"){
            if(b.mode!="OFF") return "MOCK ERR BUSY";
            id.simulate("SIM-"+cmd.substr(5));
            record(source+id.name,t);
            return "MOCK "+id.name;
        }
        if(cmd=="INFO" || cmd=="ID") return "MOCK "+id.name+" WBUS "+id.version+(id.writable?"":" READ ONLY");
        if(!id.writable && (verb=="START"||verb=="BOOST"||verb=="EXTEND"||verb=="VENT"||
           verb=="CLEAR"||verb=="UNLOCK"||verb=="TEST"||verb=="MOCK")) return "MOCK ERR UNKNOWN MODEL";
        if(!id.vent && verb=="VENT") return "MOCK ERR UNSUPPORTED";
        if(cmd=="CAPS" && !id.writable) return "MOCK READ ONLY INFO STATUS SENSORS STATS ERRORS LOG";
        if(cmd=="SENSORS" || cmd=="POWER" || cmd=="ACTUATORS")
            return "MOCK "+b.state(t)+" "+(b.mode=="HEAT"?"5000W flame=1":"0W flame=0")+
              " pump="+to_string(b.mode!="OFF"&&b.mode!="VENT")+" fan="+to_string(b.mode!="OFF");
        if(cmd=="CAPS") return string("MOCK START ")+(id.vent?"VENT ":"")+"BOOST EXTEND STOP SENSORS ACTUATORS TEST STATS ERRORS ERROR CLEAR UNLOCK LOG";
        if(cmd.rfind("TEST ",0)==0){
            if(b.mode!="OFF"||b.locked) return "MOCK ERR UNSAFE";
            string part=cmd.substr(5);
            if(part!="FAN" && part!="PUMP" && part!="GLOW" && part!="DOSER") return "MOCK ERR TEST";
            record(source+cmd,t);
            return "MOCK "+part+" SIMULATED PASS";
        }
        bool boost=cmd=="BOOST"||cmd.rfind("BOOST ",0)==0;
        string r=box.handle(sms,sender,boost?"START"+cmd.substr(5):cmd,t,nonce,save);
        if(cmd=="CLEAR" && r.rfind("MOCK OK",0)==0){
            data.faults=0;
            memset(data.errors,0,sizeof data.errors);
        }
        if(cmd=="ERRORS") r+=" stored="+to_string(std::min(8u,unsigned(data.faults)));
        string op=cmd.substr(0,cmd.find(' '));
        if(op=="START"||op=="STOP"||op=="VENT"||op=="BOOST"||op=="EXTEND"||
           op=="MOCK"||op=="CLEAR"||op=="UNLOCK"||op=="PHONE"||op=="CONFIRM"){
            bool priv=op=="PHONE" || op=="CONFIRM";
            string what=priv?op:(commandText(cmd)?cmd:"INVALID");
            record(source+what+(r.find("ERR ")!=string::npos?" ERR":" OK"),t);
        }
        return r;
    }
};
