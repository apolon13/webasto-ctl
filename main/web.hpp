#pragma once
#include "web_policy.hpp"
#include "esp_wifi.h"
#include "esp_http_server.h"
#include "lwip/sockets.h"
#include <mutex>

namespace console {
#if __has_include("web_key.hpp")
#include "web_key.hpp"
static_assert(sizeof(webKey)>=17 && sizeof(webKey)<=64,"Use 16-63 characters for the AP key");
#else
constexpr char webKey[]="";
#endif
extern const char page[] asm("_binary_console_html_start");
enum Phase {OFF,STARTING,OPEN,CLOSING};
static std::atomic<Phase> phase{OFF};
static std::atomic<uint32_t> started{},generation{},watched{},lastView{};
static std::mutex guard;
static string snapshot;
static uint32_t sampledAt=0;
struct Answer {uint32_t ticket=0;string value;};
static Answer answers[6];
static uint32_t counter=0;
static uint32_t ms(){return uint32_t(esp_timer_get_time()/1000);}
static uint32_t remaining(){
    return phase==OPEN?left(started.load(),ms()):0;
}
static bool current(uint32_t gen){
    return remaining() && generation==gen;
}
static void finish(uint32_t ticket,const string& result){
    std::lock_guard<std::mutex> lock(guard);
    auto& a=answers[ticket%6];
    if(a.ticket==ticket) a.value=result;
}
static void notify(const string& message){
    string body=BOX_PREFIX+message;
    ESP_LOGI("WEB","%s",body.c_str());
    publish("reply",body);
    if(bridging()) printf("RELAY web %s\n",body.c_str());
    if(online) esp_mqtt_client_enqueue(mqtt,(string(config::base)+"web/reply").c_str(),
        body.c_str(),body.size(),1,0,true);
}
static void update(){
    if(!remaining()) return;
    auto t=ms();
    static uint32_t last=0;
    if(t-last<500 || watched!=generation.load() || t-lastView.load()>5000) return;
    last=t;
    ctl.watch();
    auto s=stateJson();
    if(s.empty()) return;
    s.pop_back();
    s+=",\"age\":"+to_string(ctl.age())+",\"codes\":"+ctl.codes();
    s+=",\"mqtt\":"+to_string(online.load() || bridging())+",\"ppp\":"+to_string(ip.load())+
       ",\"remaining\":"+to_string((remaining()+999)/1000)+"}";
    std::lock_guard<std::mutex> lock(guard);
    if(remaining()){snapshot.swap(s);sampledAt=t;}
}
// The IDF listener is dual-stack. Accept only the SoftAP endpoint and its subnet.
static uint32_t address(int fd,bool peer){
    sockaddr_storage a{};
    socklen_t len=sizeof a;
    auto p=reinterpret_cast<sockaddr*>(&a);
    if((peer?getpeername(fd,p,&len):getsockname(fd,p,&len))!=0) return 0;
    if(a.ss_family==AF_INET) return ntohl(reinterpret_cast<sockaddr_in*>(p)->sin_addr.s_addr);
#if CONFIG_LWIP_IPV6
    if(a.ss_family==AF_INET6){
        auto& v=reinterpret_cast<sockaddr_in6*>(p)->sin6_addr;
        constexpr uint8_t mapped[12]={0,0,0,0,0,0,0,0,0,0,255,255};
        if(!memcmp(v.s6_addr,mapped,sizeof mapped)){
            uint32_t n;
            memcpy(&n,&v.s6_addr[12],4);
            return ntohl(n);
        }
    }
#endif
    return 0;
}
static esp_err_t localOnly(httpd_handle_t,int fd){
    return remaining() && address(fd,false)==0xc0a80401 &&
        (address(fd,true)>>8)==0xc0a804 ? ESP_OK:ESP_FAIL;
}
static bool header(httpd_req_t* r,const char* key,const char* value){
    char buf[64];
    return httpd_req_get_hdr_value_str(r,key,buf,sizeof buf)==ESP_OK && !strcmp(buf,value);
}
static esp_err_t respond(httpd_req_t* r,const char* text,const char* status="200 OK"){
    httpd_resp_set_status(r,status);
    return httpd_resp_sendstr(r,text);
}
#include "upload.hpp"
static esp_err_t handle(httpd_req_t* r){
    uint32_t gen=generation.load();
    if(!current(gen) || !header(r,"Host","192.168.4.1")) return ESP_FAIL;
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    httpd_resp_set_hdr(r,"X-Frame-Options","DENY");
    httpd_resp_set_hdr(r,"X-Content-Type-Options","nosniff");
    if(!strcmp(r->uri,"/")){
        lastView=ms();watched=gen;
        httpd_resp_set_type(r,"text/html; charset=utf-8");
        return respond(r,page);
    }
    httpd_resp_set_type(r,"text/plain; charset=utf-8");
    // No CORS. A cross-origin browser cannot send this header without a preflight.
    if(!header(r,"X-Box","1")) return respond(r,"Forbidden","403 Forbidden");
    if(!strcmp(r->uri,"/firmware")) return firmware(r);
    if(!strcmp(r->uri,"/logs")) return respond(r,trace::read().c_str());
#ifdef BOX_WIFI_UPDATE
    if(!strcmp(r->uri,"/ota") && r->method==HTTP_POST) return upload(r,gen);
#endif
    if(!strcmp(r->uri,"/state")){
        lastView=ms();
        watched=gen;
        string data;
        {std::lock_guard<std::mutex> lock(guard);if(ms()-sampledAt<3000) data=snapshot;}
        if(data.empty()) return respond(r,"Starting","503 Service Unavailable");
        httpd_resp_set_type(r,"application/json");
        return respond(r,data.c_str());
    }
    if(!strncmp(r->uri,"/result?id=",11)){
        string id=r->uri+11;
        if(id.size()>9 || !digits(id)) return ESP_FAIL;
        auto ticket=uint32_t(std::stoul(id));
        Answer a;
        {std::lock_guard<std::mutex> lock(guard);a=answers[ticket%6];}
        if(!ticket || a.ticket!=ticket) return respond(r,"Expired","404 Not Found");
        return a.value.empty()?respond(r,"Pending","202 Accepted"):respond(r,a.value.c_str());
    }
    if(r->method!=HTTP_POST || !r->content_len || r->content_len>64) return ESP_FAIL;
    Request q{WEB,{},{}};
    size_t pos=0;
    while(pos<r->content_len){
        int n=httpd_req_recv(r,q.body+pos,r->content_len-pos);
        if(n<=0 || !current(gen)) return ESP_FAIL;
        pos+=n;
    }
    string cmd=upper(string(q.body,pos));
    q.raw=!strcmp(r->uri,"/wbus");
    if(q.raw?diagnostic(cmd).empty():strcmp(r->uri,"/cmd") || !allowed(cmd,ctl.simulated))
        return respond(r,"Unsupported command or invalid diagnostic read","400 Bad Request");
    q.session=gen;
    if(++counter>999999999) counter=1;
    q.ticket=counter;
    {std::lock_guard<std::mutex> lock(guard);answers[counter%6]={counter,{}};}
    if(!submit(q)) return respond(r,"Queue full","503 Service Unavailable");
    return respond(r,to_string(counter).c_str(),"202 Accepted");
}
static bool listen(httpd_handle_t& server){
    httpd_config_t config=HTTPD_DEFAULT_CONFIG();
    config.max_open_sockets=3;
    config.stack_size=12288;
    config.lru_purge_enable=true;
    config.open_fn=localOnly;
    config.recv_wait_timeout=2;
    config.send_wait_timeout=2;
    if(httpd_start(&server,&config)!=ESP_OK) return false;
    for(auto uri:{"/","/state","/result","/cmd","/wbus","/logs","/firmware","/ota"}){
        httpd_uri_t u{};
        u.uri=uri;
        u.method=(!strcmp(uri,"/cmd")||!strcmp(uri,"/wbus")||!strcmp(uri,"/ota"))?HTTP_POST:HTTP_GET;
        u.handler=handle;
        if(httpd_register_uri_handler(server,&u)!=ESP_OK) return false;
    }
    return true;
}
static string status(){
    if(auto leftMs=remaining()) return "WEB ON WebastoBox http://192.168.4.1/ "+to_string((leftMs+999)/1000)+"s";
    return phase==OFF?"WEB OFF":phase==STARTING?"WEB STARTING":"WEB CLOSING";
}
static void session(){
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable=0;
    init.static_rx_buf_num=6;
    init.dynamic_rx_buf_num=10;
    init.dynamic_tx_buf_num=10;
    if(esp_wifi_init(&init)!=ESP_OK){notify("WEB ERR WIFI INIT");return;}
    auto ap=esp_netif_create_default_wifi_ap();
    wifi_config_t cfg{};
    strcpy(reinterpret_cast<char*>(cfg.ap.ssid),"WebastoBox");
    memcpy(cfg.ap.password,webKey,sizeof webKey);
    cfg.ap.channel=6;
    cfg.ap.max_connection=1;
    cfg.ap.authmode=WIFI_AUTH_WPA2_PSK;
    cfg.ap.pairwise_cipher=WIFI_CIPHER_TYPE_CCMP;
    httpd_handle_t server=nullptr;
    bool ok=ap && esp_wifi_set_storage(WIFI_STORAGE_RAM)==ESP_OK &&
        esp_wifi_set_mode(WIFI_MODE_AP)==ESP_OK &&
        esp_wifi_set_config(WIFI_IF_AP,&cfg)==ESP_OK &&
        esp_wifi_start()==ESP_OK && listen(server);
    started=ms();
    Phase expected=STARTING;
    if(ok && phase.compare_exchange_strong(expected,OPEN)){
        notify(status());
        while(remaining()) waitms(100);
    }else if(!ok) notify("WEB ERR START");
    phase=CLOSING;
    esp_wifi_stop();
    if(server) httpd_stop(server);
    if(ap) esp_netif_destroy_default_wifi(ap);
    esp_wifi_deinit();
    std::lock_guard<std::mutex> lock(guard);
    snapshot.clear();
    for(auto& a:answers) a={};
}
static void worker(void*){
    session();
    phase=OFF;
    publish("event","WEB OFF");
    vTaskDelete(nullptr);
}
static string command(const string& cmd){
    if(cmd=="WEB STATUS") return status();
    if(cmd=="WEB OFF"){
        auto p=phase.load();
        while((p==OPEN || p==STARTING) && !phase.compare_exchange_weak(p,CLOSING)){}
        return status();
    }
    if(cmd!="WEB ON") return "ERR WEB COMMAND";
    if(!webKey[0]) return "ERR WEB KEY MISSING";
    if(phase!=OFF) return status();
    ++generation;
    phase=STARTING;
    if(xTaskCreate(worker,"webSession",6144,nullptr,4,nullptr)!=pdPASS){
        phase=OFF;return "WEB ERR MEMORY";
    }
    return "WEB STARTING";
}
}
