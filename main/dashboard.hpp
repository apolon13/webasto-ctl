#pragma once
#include "controller.hpp"
namespace dashboard {
inline int mode(const string& s) {
    return s=="OFF"?0:s=="STARTING"?1:s=="HEAT"?2:s=="VENT"?3:s=="COOLING"?4:
           s=="AUX"?6:s=="IDLE"?7:s=="LOCKED"?8:s=="STOPPING"?9:5;
}
inline int fault(const string& s) {
    return s=="NONE"?0:(s=="LOW_VOLT"||s=="0x84")?1:
           (s=="IGNITION"||s=="0x83"||s=="0x03")?2:s=="UNKNOWN"?4:3;
}
inline int event(const string& line) {
    auto has=[&](const char* text){return line.find(text)!=string::npos;};
    if(has(" BOOT ")) return 0;
    if(has(" SEND FAILED")) return 10;
    if(has(" SMS SUBMITTED")) return 9;
    if(has(" ERR ")) return 8;
    if(has(" START ")||has(" BOOST ")) return 1;
    if(has(" STOP ")) return 2;
    if(has(" VENT ") && !has(" AUTO ")) return 3;
    if(has(" EXTEND ")) return 4;
    if(has(" CLEAR ")) return 5;
    if(has(" UNLOCK ")) return 6;
    if(has(" AUTO ")) return 7;
    return 11;
}
}
