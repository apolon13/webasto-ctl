#include "device.hpp"
#include <iostream>
#include <cassert>
struct Offline {
    int64_t ms()const{return 0;}
    bool wake(){return false;}
    wbus::Bytes exchange(wbus::Bytes){return {};}
};
int main(){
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
