#pragma once
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_image_format.h"
#include "esp_system.h"

namespace update {
static std::atomic<bool> pending{},busy{},cancelled{};
static const esp_partition_t *running;
static void begin(){
    running=esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    pending=esp_ota_get_state_partition(running,&state)==ESP_OK && state==ESP_OTA_IMG_PENDING_VERIFY;
    ESP_LOGI("OTA","%s %s pending=%d",esp_app_get_description()->version,running->label,int(pending.load()));
}
#if defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE) && defined(CONFIG_WEB_REAL)
#define BOX_WIFI_UPDATE
// Only the main control task touches the live heater. The HTTP task requests
// a fresh check both before writing and before selecting the boot partition.
enum Check {NONE,REQUEST,CHECKING,SAFE,REFUSED};
static std::atomic<Check> check{NONE};
static std::atomic<bool> bench{};
static bool seen=false;
static void step(){
    if(pending){
        if(now()>=15 && ip && online && heaterPort.initialized()){
            ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
            pending=false;
            ESP_LOGI("OTA","VALID %s %s",esp_app_get_description()->version,running->label);
        }else if(now()>120){
            ESP_LOGE("OTA","Health timeout, reverting");
            esp_ota_mark_app_invalid_rollback_and_reboot();
            esp_restart();
        }
    }
    seen=seen || ctl.known() || ctl.box.bus.valid;
    Check req=REQUEST;
    if(!check.compare_exchange_strong(req,CHECKING)) return;
    bool ok=false;
    if(!ctl.box.bus.running() && !cancelled){
        ctl.command(false,"","STATUS",now(),0,saveOwner);
        seen=seen || ctl.known() || ctl.box.bus.valid;
        ok=ctl.box.bus.idle() || (bench && !seen && !ctl.box.bus.running());
    }
    req=CHECKING;
    check.compare_exchange_strong(req,ok?SAFE:REFUSED);
}
static bool idle(){
    check=REQUEST;
    auto until=esp_timer_get_time()+12000000;
    while(esp_timer_get_time()<until && !cancelled){
        auto result=check.load();
        if(result==SAFE || result==REFUSED) return result==SAFE;
        waitms(40);
    }
    check=NONE;
    return false;
}
#else
static void step(){}
#endif
}
