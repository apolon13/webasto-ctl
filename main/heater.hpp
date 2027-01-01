#pragma once
#include <string>
#include <algorithm>
#include <cstdint>
#include <cstdio>
using std::string;
using std::to_string;

inline bool digits(const string& s) {
    return !s.empty() && s.find_first_not_of("0123456789")==string::npos;
}
inline bool phone(const string& s) {
    return s.size()>=9 && s.size()<=16 && s[0]=='+' && s[1]!='0' && digits(s.substr(1));
}
inline string upper(string s) {
    for(char& c:s) if(c>='a' && c<='z') c-=32;
    return s;
}
inline bool commandText(const string& s) {
    return !s.empty() && s.size()<=64 &&
      s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 +")==string::npos;
}

// Times are monotonic seconds. No GPIO or physical W-Bus operations.
struct MockWBus {
    string mode="OFF", active="NONE", history="NONE";
    int temp=5, mv=12600, starts=0, target=75;
    bool locked=false;
    int64_t end=0, since=0, total=0, last=0;
    bool running() const { return mode=="HEAT" || mode=="VENT" || mode=="STARTING"; }
    int left(int64_t t) const { return (int)std::max<int64_t>(0,end-t); }
    void stop(int64_t t) {
        if(!running()) return;
        total+=t-since;
        mode="COOLING";
        end=t+60;
    }
    void fault(string f,int64_t t) {
        stop(t);
        active=history=f;
        locked=true;
    }
    void tick(int64_t t) {
        while(last<t) {
            ++last;
            if(mode=="STARTING" && last-since>=20) mode="HEAT";
            if(mode=="HEAT" && last%10==0 && temp<target) ++temp;
            if(mode!="HEAT" && last%30==0 && temp>5) --temp;
            if(running() && last>=end) stop(last);
            if(mode=="COOLING" && last>=end) { mode="OFF"; end=0; }
        }
    }
    string state(int64_t t) const {
        return mode+" "+to_string(left(t))+"s "+to_string(temp)+"C "+to_string(mv)+"mV"+
            (locked?" LOCKED":"")+" fault="+active;
    }
    string run(const string& c,int64_t t) {
        tick(t);
        if(c=="STATUS") return "OK";
        if(c=="HELP") return "START 30, VENT 10, STOP, STATUS, EXTEND 5, TEMP, VOLT, DIAG, STATS, ERRORS, CLEAR, UNLOCK, INFO, PHONE";
        if(c=="TEMP") return to_string(temp)+"C";
        if(c=="VOLT") return to_string(mv)+"mV";
        if(c=="INFO") return "WBus simulator v1";
        if(c=="STATS") return "starts="+to_string(starts)+" runtime="+to_string(total+(running()?t-since:0))+"s";
        if(c=="DIAG" || c=="ERRORS") return "last="+history+" active="+active;
        if(c=="STOP") { stop(t); return "OK"; }
        if(c=="CLEAR" || c=="UNLOCK") {
            if(mode!="OFF" || active!="NONE") return "ERR UNSAFE";
            if(c=="CLEAR") history="NONE";
            else locked=false;
            return "OK";
        }
        if(c=="MOCK FAULT" || c=="MOCK LOW") {
            if(c=="MOCK LOW") mv=10800;
            fault(c=="MOCK LOW"?"LOW_VOLT":"IGNITION",t);
            return "OK";
        }
        if(c=="MOCK FIX") { active="NONE"; mv=12600; return "OK"; }
        auto pos=c.find(' ');
        string op=c.substr(0,pos);
        if(op!="START" && op!="VENT" && op!="EXTEND") return "ERR COMMAND";
        string arg=pos==string::npos?"30":c.substr(pos+1);
        if(!digits(arg) || arg.size()>2) return "ERR MINUTES";
        int sec=std::stoi(arg)*60;
        if(sec<60 || sec>3600) return "ERR MINUTES";
        if(locked || active!="NONE") return "ERR LOCKED";
        if(op=="EXTEND") {
            if(!running() || end+sec-since>3600) return "ERR LIMIT";
            end+=sec;
        } else {
            if(mode!="OFF") return "ERR BUSY";
            since=t; end=t+sec; ++starts;
            mode=op=="START"?"STARTING":"VENT";
        }
        return "OK";
    }
};

struct Ownership {
    string owner,pending,code;
    int64_t expires=0;
    explicit Ownership(string number):owner(number){}
    template<typename Save>
    string change(bool sms,const string& c,int64_t now,unsigned random,Save save) {
        if(!sms) return "ERR SMS ONLY";
        if(c=="PHONE") return "OWNER "+owner;
        if(c=="PHONE CANCEL"){pending.clear();return "CANCELLED";}
        if(c.rfind("PHONE ",0)==0 && phone(c.substr(6))) {
            pending=c.substr(6);
            code=to_string(100000+random%900000);
            expires=now+300;
            return "NEW "+pending+" reply CONFIRM "+code+" within 5 min";
        }
        if(c.rfind("CONFIRM ",0)==0 && !pending.empty()) {
            string next=pending;
            pending.clear();
            if(now>=expires || c.substr(8)!=code) return "ERR CONFIRM";
            if(!save(next)) return "ERR STORAGE";
            owner=next;
            return "OWNER "+owner;
        }
        return "ERR PHONE +79991234567";
    }
};

struct Box : Ownership {
    MockWBus bus;
    using Ownership::Ownership;
    template<typename Save>
    string handle(bool sms,const string& sender,string c,int64_t now,unsigned random,Save save) {
        if(sms && sender!=owner) return "";
        bus.tick(now);
        c=upper(c);
        string r;
        if(!commandText(c)) r="ERR FORMAT";
        else if(c.rfind("PHONE",0)==0 || c.rfind("CONFIRM",0)==0) {
            return "MOCK "+change(sms,c,now,random,save);
        } else r=bus.run(c,now);
        return "MOCK "+r+" "+bus.state(now);
    }
};
