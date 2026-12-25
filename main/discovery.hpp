#pragma once
#include "heater.hpp"
// Payloads after transport framing. Only simulator names grant write access.
struct Identity {
    string name,version;
    bool writable=false,vent=false;
    template<class Read> void probe(Read read){
        name=read(0x51,0x0b);
        auto v=read(0x51,0x0a);
        version="unknown";
        if(v.size()==1) version=to_string((unsigned char)v[0]>>4)+"."+to_string(v[0]&15);
        writable=(name=="SIM-COMBI"||name=="SIM-HEAT") && version=="3.3";
        vent=writable && name=="SIM-COMBI";
    }
    void simulate(string model) {
        probe([model](int,int reg){return reg==0x0b?model:string(1,0x33);});
    }
};
