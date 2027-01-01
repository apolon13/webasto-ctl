#pragma once
#include <cstdint>

namespace eco {
constexpr int mqttKeepaliveSec=180;
constexpr int idleReportSec=600;
constexpr int activeReportSec=15;
constexpr int idlePollMs=120000;
constexpr int commandHoldSec=5;
inline int pollMs(bool running,bool watching){
    return running?2000:watching?3000:idlePollMs;
}
inline int reportSec(bool off,bool web){
    return off && !web?idleReportSec:activeReportSec;
}
inline bool standby(int64_t now,int64_t holdUntil,bool off,bool web){
    return off && !web && now>=holdUntil;
}
}
