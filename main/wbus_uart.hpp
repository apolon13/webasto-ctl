#pragma once
#include "wbus.hpp"
#include "trace.hpp"
#include "driver/uart.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace wbus {
class Uart {
    static constexpr auto uart=UART_NUM_1;
    static constexpr int tx=CONFIG_WEB_TX, rx=CONFIG_WEB_RX;
    static_assert(tx!=rx && tx!=16 && tx!=17 && rx!=16 && rx!=17 &&
                  tx!=1 && tx!=3 && rx!=1 && rx!=3,"UART pins overlap");
    bool ready=false;
    int64_t lastTx=0;
    static void delayUntil(int64_t us) {
        auto remaining=us-esp_timer_get_time();
        if(remaining>0) esp_rom_delay_us(uint32_t(remaining));
    }
    bool send(const uint8_t *data,size_t len) {
        return uart_write_bytes(uart,data,len)==int(len) &&
               uart_wait_tx_done(uart,pdMS_TO_TICKS(100))==ESP_OK;
    }
public:
    int64_t ms() const { return esp_timer_get_time()/1000; }
    bool initialized() const {return ready;}
    void begin() {
        uart_config_t cfg{};
        cfg.baud_rate=2400;
        cfg.data_bits=UART_DATA_8_BITS;
        cfg.parity=UART_PARITY_EVEN;
        cfg.stop_bits=UART_STOP_BITS_1;
        cfg.flow_ctrl=UART_HW_FLOWCTRL_DISABLE;
        cfg.source_clk=UART_SCLK_REF_TICK; // 1 MHz, divisor fits at 400 baud
        ready=uart_param_config(uart,&cfg)==ESP_OK &&
              uart_set_pin(uart,tx,rx,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE)==ESP_OK &&
              uart_driver_install(uart,1024,0,0,nullptr,0)==ESP_OK &&
              uart_set_rx_timeout(uart,1)==ESP_OK;
    }
    bool busy() {
        uint8_t data[128];
        return !ready || uart_read_bytes(uart,data,sizeof data,0)!=0;
    }
    bool wake() {
        if(!ready) return false;
        uint8_t b=0;
        // Old Telestart traffic can accumulate while the controller is idle.
        if(uart_flush_input(uart)!=ESP_OK ||
           uart_read_bytes(uart,&b,1,pdMS_TO_TICKS(350))!=0 ||
           uart_set_baudrate(uart,400)!=ESP_OK) return false;
        auto t=esp_timer_get_time();
        bool sent=send(&b,1);
        if(uart_set_baudrate(uart,2400)!=ESP_OK || !sent) return false;
        // The 27.5 ms byte includes the first 2.5 ms of the HIGH interval.
        vTaskDelay(1);
        delayUntil(t+50000);
        int n=uart_read_bytes(uart,&b,1,0);
        trace::append(n==1 && !b?"WBUS WAKE 400 TX 00 ECHO 00":"WBUS WAKE 400 TX 00 no valid echo");
        return (n==0 || (n==1 && b==0)) && !busy();
    }
    Bytes exchange(const Bytes& request) {
        if(!ready) return {};
        if(ms()-lastTx<30) vTaskDelay(pdMS_TO_TICKS(30));
        if(busy() || !send(request.data(),request.size())) return {};
        Bytes raw;
        auto deadline=ms()+450;
        while(ms()<deadline && raw.size()<request.size()+257) {
            uint8_t b;
            int n=uart_read_bytes(uart,&b,1,pdMS_TO_TICKS(20));
            if(n<0) return {};
            if(!n) continue;
            raw.push_back(b);
            if(raw.size()<=request.size() && b!=request[raw.size()-1]) break;
            if(raw.size()==request.size()+2)
                deadline=ms()+100+5*raw.back(); // payload can exceed 100 bytes
            if(raw.size()>=request.size()+2 &&
               raw.size()>=request.size()+2+raw[request.size()+1]) break;
        }
        lastTx=ms();
        trace::wire("TX",request.data(),request.size());
        size_t echo=raw.size()>=request.size() && !memcmp(raw.data(),request.data(),request.size()) ? request.size():0;
        if(echo) trace::wire("ECHO",raw.data(),echo);
        if(raw.size()>echo) trace::wire("RX",raw.data()+echo,raw.size()-echo);
        else trace::append("WBUS RX timeout");
        return raw;
    }
};
}
