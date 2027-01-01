#include "device.hpp"
#include "sms.hpp"
#include <iostream>
#include <cassert>
struct Offline {
    int64_t ms()const{return 0;}
    bool wake(){return false;}
    wbus::Bytes exchange(wbus::Bytes){return {};}
};
int main(){
    // SMS-DELIVER fixtures generated from the actual Rightech payloads.
    string expected,pdu,from,body;
    while(std::cin>>pdu && std::getline(std::cin,expected)){
        expected.erase(0,1);
        assert(decodeSms(pdu,from,body) && upper(body)==expected);
        if(expected=="NET") continue; // handled before the heater controller
        device::Mock a(from),b(from);
        a.restore({}); b.restore({});
        auto save=[](string){return false;};
        assert(a.command(true,"+1999",body,0,1,save).empty());
        auto reply=a.command(true,from,body,0,1,save);
        assert(!reply.empty() && reply==b.command(false,"",expected,0,1,save));
        assert(reply.find("ERR COMMAND")==string::npos);
    }
    Offline port;
    wbus::Live<Offline> real(port,"");
    device::Mock mock("");
    real.restore({});mock.restore({});
    for(auto op:{"MOCK LOW","TEST FAN","UNLOCK","BOOST 10","VENT 10"}){
        auto result=real.command(false,"",op,0,0,[](string){return false;});
        assert(result=="WBUS ERR UNSUPPORTED");
    }
    assert(mock.debug("50 05").find("MOCK TX F4 03 50 05")==0);
    assert(mock.debug("56 03")=="ERR INVALID");
    std::cout<<device::state(mock,0,20,1)<<'\n'<<device::state(real,0,20,1)<<'\n';
}
