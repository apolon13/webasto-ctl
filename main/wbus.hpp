#pragma once
#include <vector>
#include <cstdint>
#include <algorithm>

namespace wbus {
using Bytes = std::vector<uint8_t>;
inline uint8_t checksum(const Bytes& data) {
    uint8_t v=0;
    for(auto byte:data) v^=byte;
    return v;
}
inline Bytes frame(uint8_t addr, Bytes body) {
    Bytes out{addr,uint8_t(body.size()+1)};
    out.insert(out.end(),body.begin(),body.end());
    out.push_back(checksum(out));
    return out;
}
inline int word(const Bytes& b,size_t pos) { return b[pos]*256+b[pos+1]; }

// An echoing transceiver must return the complete request before the reply.
// A NAK, a partial packet or a collision never counts as an acknowledgement.
inline bool decode(const Bytes& tx,const Bytes& wire,Bytes& result) {
    result.clear();
    if(tx.size()<4 || wire.size()<tx.size()+4 ||
       !std::equal(tx.begin(),tx.end(),wire.begin())) return false;
    Bytes rx(wire.begin()+tx.size(),wire.end());
    if(rx[0]!=uint8_t((tx[0]<<4)|(tx[0]>>4)) || rx.size()!=size_t(rx[1])+2 ||
       rx[2]!=(tx[2]|0x80) || checksum(rx)) return false;
    if(tx[0]==0xf4 && (rx.size()<5 || rx[3]!=tx[3])) return false;
    result.assign(rx.begin()+(tx[0]==0xf4?4:3),rx.end()-1);
    return true;
}

template<class Port>
struct Link {
    Port& port;
    bool exchange(uint8_t address, const Bytes& body,Bytes& reply) {
        auto tx=frame(address,body);
        return decode(tx,port.exchange(tx),reply);
    }
    Bytes read(uint8_t group,uint8_t index,int code=-1) {
        Bytes r,body{group,index};
        if(code>=0) body.push_back(uint8_t(code));
        if(!exchange(0xf4,body,r)) return {};
        return r;
    }
    bool identify() {
        if(!port.wake() || read(0x51,10)!=Bytes{0x33}) return false;
        auto name=read(0x51,11);
        while(!name.empty() && (name.back()==32 || !name.back())) name.pop_back();
        return name==Bytes{'E','U','C','D'} &&
            read(0x51,1)==Bytes{9,1,16,66,81} &&
            read(0x51,12)==Bytes{0x31,0x3c,0xc0,0xe3,0x3f,0x80,0};
    }
    bool start() { Bytes r; return exchange(0x24,{0x20,0xff},r) && r==Bytes{0xff}; }
    bool keep() { Bytes r; return exchange(0x24,{0x44,0x20,0},r) && r==Bytes{0}; }
    bool stop() { Bytes r; return exchange(0x24,{0x10},r) && r.empty(); }
    bool clear() { Bytes r; return exchange(0xf4,{0x56,3},r) && r.empty(); }
};
}
