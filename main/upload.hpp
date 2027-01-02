// Included inside namespace console, after the AP session and header checks.
static esp_err_t firmware(httpd_req_t *r){
    string msg=string(esp_app_get_description()->version)+" "+update::running->label+
        (update::pending?" pending":" ready");
#ifdef BOX_WIFI_UPDATE
    msg+=" OTA";
#endif
    return respond(r,msg.c_str());
}
#ifdef BOX_WIFI_UPDATE
static esp_err_t upload(httpd_req_t *r,uint32_t gen){
    using namespace update;
    const auto dest=esp_ota_get_next_update_partition(nullptr);
    auto reject=[&](const char *why){
        httpd_resp_set_hdr(r,"Connection","close");
        respond(r,why,"409 Conflict");
        return ESP_FAIL; // discard unread request bytes
    };
    if(!dest || pending || busy || remaining()<150000 || !current(gen) ||
       r->content_len<1024 || r->content_len>dest->size ||
       !header(r,"Content-Type","application/octet-stream")) return reject("Invalid size, session or update state");
    cancelled=false;
    bench=header(r,"X-Box-Bench","disconnected");
    busy=true;
    esp_ota_handle_t h=0;
    auto fail=[&](const char *why){
        if(h) esp_ota_abort(h);
        busy=false;
        ESP_LOGW("OTA","%s",why);
        return reject(why);
    };
    auto start=ms();
    auto active=[&]{return current(gen) && !cancelled && ms()-start<120000;};
    if(!idle() || !active()) return fail("Heater not confirmed idle");
    uint8_t buf[2048];
    size_t pos=0;
    while(pos<r->content_len){
        int n=httpd_req_recv(r,reinterpret_cast<char*>(buf),std::min(sizeof buf,r->content_len-pos));
        if(n<=0 || !active()) return fail("Interrupted");
        if(!pos && (buf[0]!=ESP_IMAGE_HEADER_MAGIC ||
            esp_ota_begin(dest,OTA_WITH_SEQUENTIAL_WRITES,&h)!=ESP_OK)) return fail("Invalid image or slot");
        if(esp_ota_write(h,buf,n)!=ESP_OK) return fail("Write failed");
        pos+=n;
    }
    auto rc=esp_ota_end(h);
    h=0;
    if(rc!=ESP_OK) return fail("Image integrity error");
    esp_app_desc_t desc{};
    esp_image_metadata_t meta{};
    esp_partition_pos_t loc{dest->address,dest->size};
    if(esp_image_verify(ESP_IMAGE_VERIFY,&loc,&meta)!=ESP_OK || meta.image_len!=pos ||
       !meta.image.hash_appended || esp_ota_get_partition_description(dest,&desc)!=ESP_OK ||
       strncmp(desc.project_name,"webasto",sizeof desc.project_name) ||
       strncmp(desc.version,"EUCD-ota.",9) || !memchr(desc.version,0,sizeof desc.version))
        return fail("Expected WebastoBox EUCD OTA image");
    if(!active() || !idle() || !active() || remaining()<5000) return fail("Session ended or heater busy");
    if(esp_ota_set_boot_partition(dest)!=ESP_OK) return fail("Boot selection failed");
    ESP_LOGI("OTA","Selected %s %s",dest->label,desc.version);
    respond(r,"Accepted. Rebooting.","202 Accepted");
    waitms(600);
    esp_restart();
    return ESP_OK;
}
#endif
