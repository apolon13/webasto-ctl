#include "settings.hpp"
#include "controller.hpp"
#include "device.hpp"
#include "faults.hpp"
#include "sms.hpp"
#include "storage.hpp"
#include <atomic>
#include <ctime>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "eco.hpp"
#include "esp_pm.h"
#include "esp_private/esp_clk.h"
#include "esp_random.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_crt_bundle.h"
#include "mqtt_client.h"
#include "esp_tls.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_modem_config.h"
#include "cxx_include/esp_modem_dte.hpp"
#include "cxx_include/esp_modem_api.hpp"

#ifdef CONFIG_WEB_REAL
#include "wbus_uart.hpp"
static wbus::Uart heaterPort;
static wbus::Live<wbus::Uart> ctl(heaterPort,config::owner);
#define BOX_PREFIX "WBUS "
static constexpr char journal[]="logReal";
#else
static device::Mock ctl(config::owner);
#define BOX_PREFIX "MOCK "
static constexpr char journal[]="log1";
#endif
static nvs_handle_t store;
static std::atomic<bool> ip{},online{},refresh{};
static std::atomic<int> signalQ{99},reg{-1};
static esp_mqtt_client_handle_t mqtt;
static std::atomic<bool> testing{};
static std::atomic<int> probeUntil{};
static void probe(void*){
    esp_tls_cfg_t options{};
    options.crt_bundle_attach=esp_crt_bundle_attach;
    options.timeout_ms=15000;
    auto tls=esp_tls_init();
    const char host[]="dev.rightech.io";
    bool success=tls && esp_tls_conn_new_sync(host,sizeof(host)-1,8883,&options,tls)==1;
    if(tls) esp_tls_conn_destroy(tls);
    ESP_LOGI("LINK","TLS 8883 %s",success?"verified":"failed");
    probeUntil=0;
    testing=false;
    vTaskDelete(nullptr);
}
static QueueHandle_t inbox,outbox,receipts;
enum Source {SMS, MQTT, USB, WEB};
struct Request { Source src; char from[18]; char body[65]; sms_store::Slot slot{}; int64_t queued=0; uint32_t session=0,ticket=0; bool raw=false; };
struct Reply { char to[18]; char body[161]; sms_store::Slot slot{}; };
static QueueHandle_t stops;
static int64_t lastStop=-1;
static bool submit(Request& r) {
    r.queued=esp_timer_get_time();
    if(upper(r.body)=="STOP") return xQueueSend(stops,&r,0)==pdTRUE;
    return xQueueSend(inbox,&r,0)==pdTRUE;
}
static int64_t now(){return esp_timer_get_time()/1000000;}
static void waitms(int n){vTaskDelay(pdMS_TO_TICKS(n));}
#if !defined(CONFIG_WEB_REAL) && __has_include("bridge_key.hpp")
#define MOCK_RELAY
#include "bridge.hpp"
#else
static bool bridging(){return false;}
#endif
static bool saveOwner(const string& s){
    return nvs_set_str(store,"owner",s.c_str())==ESP_OK && nvs_commit(store)==ESP_OK;
}
static void persist(){
    if(nvs_set_blob(store,journal,&ctl.data,sizeof ctl.data)!=ESP_OK || nvs_commit(store)!=ESP_OK)
        ESP_LOGE("BOX","journal write failed");
}
static string topic(const char* item){
    return string(config::base)+"v2/"+item;
}
static void publish(const char* key,const string& value){
    if(bridging()) printf("RELAY %s %s\n",key,value.c_str());
    if(online && esp_mqtt_client_enqueue(mqtt,topic(key).c_str(),value.c_str(),value.size(),1,0,true)<0)
        ESP_LOGW("BOX","publish failed");
}
static string stateJson(){
    return device::state(ctl,now(),signalQ.load(),reg.load());
}
#include "trace.hpp"
#include "update.hpp"
#include "web.hpp"
static void telemetry(){
    auto json=stateJson();
    if(json.empty()) return;
    publish("state",json);
    printf("BOX %s\n",json.c_str());
}
static void mqttEvent(void*,esp_event_base_t,int32_t id,void* arg){
    auto e=static_cast<esp_mqtt_event_handle_t>(arg);
    if(id==MQTT_EVENT_ERROR) ESP_LOGE("LINK","MQTT error %d",int(e->error_handle->error_type));
    if(id==MQTT_EVENT_CONNECTED){
        esp_mqtt_client_subscribe(e->client,topic("cmd").c_str(),1);
        esp_mqtt_client_subscribe(e->client,(string(config::base)+"web/cmd").c_str(),1);
    }
    if(id==MQTT_EVENT_SUBSCRIBED){online=true; refresh=true; ESP_LOGI("LINK","MQTT subscribed");}
    if(id==MQTT_EVENT_DISCONNECTED) online=false;
    if(id!=MQTT_EVENT_DATA || e->retain || e->current_data_offset || e->data_len<1 ||
       e->data_len>64 || e->data_len!=e->total_data_len || !e->topic) return;
    string channel(e->topic,e->topic_len);
    bool webOnly=channel==string(config::base)+"web/cmd";
    if(!webOnly && channel!=topic("cmd")) return;
    Request r{MQTT,{},{}};
    string cmd(e->data,e->data_len);
    if(webOnly && upper(cmd).rfind("WEB ",0)!=0) return;
    if(!commandText(cmd)) { publish("reply",BOX_PREFIX "ERR FORMAT"); return; }
    if(e->dup && upper(cmd)!="STOP") {publish("reply",BOX_PREFIX "ERR DUP");return;}
    memcpy(r.body,cmd.data(),cmd.size());
    if(!submit(r)) publish("reply",BOX_PREFIX "ERR BUSY");
}
static void network(void*,esp_event_base_t,int32_t id,void*){
    if(id==IP_EVENT_PPP_GOT_IP){ip=true; ESP_LOGI("LINK","PPP connected");}
    if(id==IP_EVENT_PPP_LOST_IP) ip=false;
}
static void cloud(){
    if((!config::mqtt && probeUntil<=now()) || mqtt || !ip) return;
    static bool syncing=false;
    if(!syncing){
        esp_sntp_config_t cfg=ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        syncing=esp_netif_sntp_init(&cfg)==ESP_OK;
    }
    if(time(nullptr)<1735689600) return;
    if(!config::mqtt){
        if(!testing.exchange(true) && xTaskCreate(probe,"test_tls",12288,nullptr,4,nullptr)!=pdPASS) testing=false;
        return;
    }
    esp_mqtt_client_config_t c{};
    c.broker.address.uri=config::host;
    c.broker.verification.crt_bundle_attach=esp_crt_bundle_attach;
    c.credentials.client_id=config::client;
    c.credentials.username=config::user;
    c.credentials.authentication.password=config::password;
    c.network.reconnect_timeout_ms=10000;
    c.session.keepalive=eco::mqttKeepaliveSec;
    mqtt=esp_mqtt_client_init(&c);
    if(!mqtt) return;
    ESP_ERROR_CHECK(esp_mqtt_client_register_event(mqtt,MQTT_EVENT_ANY,mqttEvent,nullptr));
    ESP_ERROR_CHECK(esp_mqtt_client_start(mqtt));
}
struct Receipt {bool submitted,removed;};
struct Notice { char mem[3]; int index; };
static QueueHandle_t notices;
using esp_modem::command_result;
using esp_modem::modem_mode;
using esp_modem::DCE;
static bool at(DCE& m,const string& cmd){
    string out;
    return m.at(cmd,out,2500)==command_result::OK;
}
static command_result incoming(uint8_t* bytes,size_t len){
    string s((char*)bytes,len);
    size_t i=0;
    while((i=s.find("+CMTI:",i))!=string::npos){
        Notice item{};
        auto end=s.find('\n',i);
        if(end==string::npos) break;
        if(sscanf(s.c_str()+i,"+CMTI: \"%2[A-Z]\",%d",item.mem,&item.index)==2 &&
           string(item.mem)=="ME" &&
           item.index>=0 && item.index<65536) xQueueSend(notices,&item,0);
        i=end+1;
    }
    return command_result::TIMEOUT;
}
static string querySms(DCE& m,const string& cmd){
    string out;
    if(m.at_raw(cmd+"\r",out,"\r\nOK\r\n","ERROR",5000)!=command_result::OK) return {};
    return out;
}
static string storage(DCE& m){
    string out;
    if(m.at("AT+CPMS?",out,3000)!=command_result::OK) return {};
    return out;
}
static bool enableSms(DCE& m){
    if(!at(m,"AT+CMGF=0") || !at(m,sms_store::select)) return false;
    string stores=storage(m);
    ESP_LOGI("SMS","%s",stores.c_str());
    if(!sms_store::verified(stores) || !at(m,"AT+CNMI=2,1,0,0,0")) {
        ESP_LOGE("SMS","storage or CNMI failed"); return false;
    }
    ESP_LOGI("SMS","ready: ME notifications");
    return true;
}
static void readSms(DCE& m,const Notice& n){
    if(string(n.mem)!="ME" || !sms_store::verified(storage(m))) return;
    auto pdu=sms_store::extract(querySms(m,"AT+CMGR="+to_string(n.index)),0);
    string from,body;
    if(!decodeSms(pdu,from,body)) return;
    Request r{SMS,{},{}};
    r.slot.index=n.index;
    strcpy(r.slot.pdu,pdu.c_str());
    strcpy(r.from,from.c_str()); strcpy(r.body,body.c_str());
    if(!submit(r)) ESP_LOGW("SMS","queue full");
}
class A7670 : public esp_modem::SIM7600 {
public:
    using SIM7600::SIM7600;
    bool setup_data_mode() override {
        // A newly opened CMUX channel can miss the first echo-off command.
        for(int attempt=1;attempt<=4;++attempt){
            auto rc=set_echo(false);
            if(rc==command_result::OK){
                ESP_LOGI("LINK","CMUX ATE0 OK attempt %d",attempt);
                if(set_pdp_context(*pdp)==command_result::OK) return true;
                ESP_LOGW("LINK","CGDCONT failed");
                return false;
            }
            ESP_LOGW("LINK","CMUX ATE0 %s attempt %d",rc==command_result::TIMEOUT?"timeout":"failed",attempt);
            if(attempt==3){
                waitms(1100);
                auto escape=set_command_mode();
                ESP_LOGI("LINK","CMUX escape ACK=%d",int(escape==command_result::OK));
                waitms(1100);
            }else waitms(400);
        }
        return false;
    }
    command_result set_data_mode() override {
        auto rc=SIM7600::set_data_mode();
        ESP_LOGI("LINK","ATD*99# %s",rc==command_result::OK?"connected":rc==command_result::TIMEOUT?"timeout":"failed");
        return rc;
    }
};
static void modemTask(void*){
    esp_modem_dte_config_t uart=ESP_MODEM_DTE_DEFAULT_CONFIG();
#ifdef CONFIG_IDF_TARGET_ESP32C3
    // Seeed XIAO ESP32C3 header D2 (TX), D3 (RX). USB uses the native console.
    uart.uart_config.port_num=UART_NUM_1;
    uart.uart_config.tx_io_num=4; uart.uart_config.rx_io_num=5;
#else
    uart.uart_config.port_num=UART_NUM_2;
    uart.uart_config.tx_io_num=16; uart.uart_config.rx_io_num=17;
#endif
    uart.uart_config.baud_rate=115200;
    ESP_LOGI("MODEM","UART%d TX GPIO%d RX GPIO%d @ 115200",int(uart.uart_config.port_num),
             int(uart.uart_config.tx_io_num),int(uart.uart_config.rx_io_num));
    uart.uart_config.rts_io_num=-1; uart.uart_config.cts_io_num=-1;
    uart.dte_buffer_size=4096; uart.task_stack_size=6144;
    auto dte=esp_modem::create_uart_dte(&uart);
    esp_netif_config_t ppp=ESP_NETIF_DEFAULT_PPP();
    auto net=esp_netif_new(&ppp);
    esp_modem_dce_config_t cfg=ESP_MODEM_DCE_DEFAULT_CONFIG(config::apn);
    auto modem=std::make_unique<DCE>(dte,std::make_shared<A7670>(dte,&cfg),net);
    assert(modem);
    auto& m=*modem;
    m.set_urc(incoming);
    while(true){
        while(!at(m,"AT")) {
            ESP_LOGW("MODEM","recovering UART");
            if(m.set_mode(modem_mode::AUTODETECT) && m.get_mode()==modem_mode::CMUX_MANUAL_MODE){
                m.set_mode(modem_mode::CMUX_MANUAL_COMMAND);
                m.set_mode(modem_mode::CMUX_MANUAL_EXIT);
            }
            waitms(2000);
        }
        at(m,"ATE0");
        string result;
        if(m.at("AT+CGMM",result,2500)==command_result::OK)
            ESP_LOGI("MODEM","AT OK model %.48s",result.c_str());
        else ESP_LOGI("MODEM","AT OK, model unavailable");
        result.clear();
        if(m.at("AT+CPIN?",result,2500)!=command_result::OK || result.find("READY")==string::npos){
            ESP_LOGW("MODEM","SIM not ready: %.48s",result.c_str());
            waitms(3000); continue;
        }
        if(!at(m,"AT+CMGF=0")) {waitms(3000);continue;}
        ESP_LOGI("MODEM","UART OK SIM READY");
        if(!enableSms(m)){waitms(3000);continue;}
        int64_t retry=0, stats=0;
        bool mux=false;
        while(true){
            auto t=now();
            if(t>=stats){
                int quality=99,ber=99,mode=0,status=-1;
                if(m.get_signal_quality(quality,ber)!=command_result::OK) break;
                signalQ=quality;
                result.clear(); m.at("AT+CEREG?",result,3000);
                sscanf(result.c_str(),"+CEREG: %d,%d",&mode,&status);
                reg=status;
                ESP_LOGI("MODEM","LTE=%d CSQ=%d",status,quality);
                stats=t+30;
            }
            if(!config::mqtt && mux && probeUntil<=t && !testing){
                ESP_LOGI("LINK","returning to SMS");
                break;
            }
            if((config::mqtt || probeUntil>t) && !ip && t>=retry && (reg==1||reg==5)){
                if(mux) m.set_mode(modem_mode::COMMAND_MODE);
                mux=m.set_mode(modem_mode::CMUX_MODE);
                ESP_LOGI("LINK","CMUX data setup=%d",mux);
                retry=t+90;
                if(!mux){
                    ESP_LOGW("LINK","Data session failed, modem mode=%d",int(m.get_mode()));
                    m.set_mode(modem_mode::COMMAND_MODE);
                    for(auto query:{"AT+CEER","AT+CGATT?","AT+CGACT?"}){
                        string diagnostic;
                        if(m.at(query,diagnostic,2000)==command_result::OK)
                            ESP_LOGI("LINK","%s %.96s",query,diagnostic.c_str());
                    }
                }
                at(m,"ATE0"); if(!enableSms(m)) break;
            }
            Reply msg{};
            if(xQueueReceive(outbox,&msg,0)){
                bool ok=at(m,"AT+CMGF=1") && at(m,"AT+CSCS=\"GSM\"") &&
                    m.send_sms(msg.to,msg.body)==command_result::OK;
                ESP_LOGI("SMS","reply %s",ok?"submitted":"failed");
                bool restored=at(m,"AT+CMGF=0");
                bool removed=sms_store::cleanup(msg.slot,ok && restored,
                    [&](const string& cmd){return cmd=="AT+CPMS?"?storage(m):querySms(m,cmd);},
                    [&](const string& cmd){return at(m,cmd);});
                Receipt receipt{ok,removed};
                xQueueSend(receipts,&receipt,0);
                if(!restored) break;
            }
            Notice n{}; if(xQueueReceive(notices,&n,0)) readSms(m,n);
            waitms(250);
        }
        if(mux) m.set_mode(modem_mode::COMMAND_MODE);
        waitms(2000);
    }
}
// Only the application task changes the CPU clock. Keep APB at 80 MHz
// and both UARTs awake, including while PPP and SMS share the modem.
static int64_t fastUntil=30;
static void cpuStandby(bool idle){
    static int applied=0;
    int target=idle?80:160;
    if(target==applied) return;
    esp_pm_config_t pm{};
    pm.min_freq_mhz=pm.max_freq_mhz=target;
    esp_err_t err=esp_pm_configure(&pm);
    applied=target;
    if(err!=ESP_OK){
        ESP_LOGW("ECO","CPU change unavailable: %s",esp_err_to_name(err));
        return;
    }
    ESP_LOGI("ECO","%s CPU=%d MHz",idle?"standby":"active",int(esp_clk_cpu_freq()/1000000));
}
static void dispatch(const Request& req){
    string cmd=upper(req.body);
    bool sms=req.src==SMS;
    if(sms && ctl.box.owner!=req.from) return;
    auto us=esp_timer_get_time();
    auto op=cmd.substr(0,cmd.find(' '));
    if(req.src==WEB && !console::current(req.session)) return;
    cpuStandby(false);
    fastUntil=now()+eco::commandHoldSec;
    if(op=="WEB" && req.src==MQTT){
        string reply=us-req.queued>10000000?"ERR STALE":console::command(cmd);
        console::notify(reply);
        return;
    }
    if(req.src==WEB && req.raw){
        console::finish(req.ticket,us-req.queued>3000000?"ERR STALE":ctl.debug(cmd));
        return;
    }
    if(cmd=="STOP") lastStop=us;
    bool stale=req.src!=USB && (op=="START" || op=="EXTEND" || op=="CLEAR" || op=="BOOST" || op=="VENT") &&
               (req.queued<=lastStop || us-req.queued>10000000);
    auto before=ctl.data.seq;
    string result;
    if(op=="STOP") update::cancelled=true;
    if((update::pending || update::busy) && (op=="START" || op=="EXTEND" || op=="CLEAR"))
        result=BOX_PREFIX "ERR OTA BUSY";
    else if(op=="WEB") result=BOX_PREFIX "ERR MQTT ONLY";
    else if(cmd=="LINK" && req.src==USB && !config::mqtt){
        probeUntil=int(now())+75;
        result="TLS probe requested";
    } else if(cmd=="NET") result=BOX_PREFIX "LTE="+to_string(reg.load())+" CSQ="+to_string(signalQ.load())+
        " PPP="+to_string(ip.load())+" MQTT="+to_string(online.load() || bridging());
    else if(stale) result=BOX_PREFIX "ERR STALE";
    else if(req.src==WEB) result=ctl.command(false,"",cmd,now(),0,saveOwner,false,true);
    else result=ctl.command(sms,req.from,cmd,now(),esp_random(),saveOwner,req.src==USB);
    if(result.empty()) return;
    result=faults::annotate(result,sms);
    if(sms && before==ctl.data.seq && cmd!="LOG" && cmd.rfind("LOG ",0)!=0)
        ctl.record(result.find("ERR ")!=string::npos?"SMS QUERY ERR":"SMS QUERY OK",now());
    if(before!=ctl.data.seq) {
        persist();
        publish("event",faults::annotate(ctl.data.events[(ctl.data.seq-1)%32],false));
    }
    if(req.src==WEB){
        console::finish(req.ticket,result);
        if(before!=ctl.data.seq) refresh=true;
        return;
    }
    if(sms){
        Reply msg{};
        msg.slot=req.slot;
        strcpy(msg.to,req.from);
        snprintf(msg.body,sizeof msg.body,"%.160s",result.c_str());
        if(!xQueueSend(outbox,&msg,0)) ESP_LOGW("SMS","reply queue full");
    }else if(req.src==MQTT) publish("reply",result);
    else printf("REPLY %s\n",result.c_str());
    telemetry();
}
extern "C" void app_main(){
    trace::begin();
    update::begin();
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(nvs_open("heater1",NVS_READWRITE,&store));
    char owner[18]{};
    size_t sz=sizeof owner;
    auto err=nvs_get_str(store,"owner",owner,&sz);
    if(err==ESP_OK && phone(owner)) ctl.box.owner=owner;
    else if(err!=ESP_ERR_NVS_NOT_FOUND) ctl.box.owner.clear();
    static Snapshot saved;
    sz=sizeof saved;
    err=nvs_get_blob(store,journal,&saved,&sz);
    if(err!=ESP_ERR_NVS_NOT_FOUND) ESP_ERROR_CHECK(err);
    ctl.restore(saved);persist();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,ESP_EVENT_ANY_ID,network,nullptr));
    inbox=xQueueCreate(12,sizeof(Request)); outbox=xQueueCreate(8,sizeof(Reply));
    notices=xQueueCreate(24,sizeof(Notice));
    receipts=xQueueCreate(12,sizeof(Receipt));
    assert(inbox && outbox && notices && receipts);
    stops=xQueueCreate(3,sizeof(Request));
    assert(stops);
#ifdef CONFIG_WEB_REAL
    heaterPort.begin();
    ESP_LOGI("BOX","REAL EUCD UART1 TX%d RX%d",CONFIG_WEB_TX,CONFIG_WEB_RX);
#elif CONFIG_IDF_TARGET_ESP32C3
    ESP_LOGI("BOX","MOCK ONLY ESP32-C3 USB Serial/JTAG, modem UART1");
#else
    ESP_LOGI("BOX","MOCK ONLY UART RX17 TX16 MQTT=%d",config::mqtt);
#endif
    BaseType_t created=xTaskCreate(modemTask,"a7670",12288,nullptr,5,nullptr);
    assert(created==pdPASS);
    cpuStandby(false);
    int64_t next=0;
    string line;
    while(true){
        auto t=now();
        cloud();
        Receipt receipt{};
        if(xQueueReceive(receipts,&receipt,0)){
            refresh=true;
            ctl.record(!receipt.submitted?"SMS SEND FAILED":
                (receipt.removed?"SMS SUBMITTED DELETED":"SMS SUBMITTED KEPT"),t);
            persist();
            publish("event",faults::annotate(ctl.data.events[(ctl.data.seq-1)%32],false));
        }
        Request r{};
        if(xQueueReceive(stops,&r,0)) dispatch(r);
        if(ctl.tick(t)){
            persist();refresh=true;
            publish("event",faults::annotate(ctl.data.events[(ctl.data.seq-1)%32],false));
        }
        update::step();
        console::update();
        bool off=ctl.box.bus.mode=="OFF" && !ctl.box.bus.running();
        bool web=console::phase!=console::OFF;
        cpuStandby(eco::standby(t,fastUntil,off,web));
        auto interval=eco::reportSec(off,web);
        if(next>t+interval) next=t+interval;
        if(refresh.exchange(false)||t>=next){telemetry();next=t+interval;}
        if(xQueueReceive(inbox,&r,pdMS_TO_TICKS(40))) dispatch(r);
        char c;
        for(int i=0;i<65 && read(STDIN_FILENO,&c,1)==1;i++){
            if(c=='\n'||c=='\r'){
#ifdef MOCK_RELAY
                if(line=="BRIDGE" || line.rfind("@",0)==0) bridgeLine(line);
                else
#endif
                if(commandText(line)){
                    Request local{USB,{},{}};
                    strcpy(local.body,line.c_str());dispatch(local);
                }
                line.clear();
                break;
            }else if(line.size()<99) line+=c;
        }
    }
}
