#pragma once
#include "heater.hpp"

namespace faults {
// Keep raw IDs for diagnostics. GSM text mode requires short ASCII labels.
inline string describe(const string& code,bool sms){
    if(code=="NONE" || code=="UNKNOWN") return code;
    struct Entry {const char *id,*ru,*en;};
    static constexpr Entry table[]={
        {"IGNITION","Ошибка розжига","Ignition failed"},
        {"LOW_VOLT","Низкое напряжение","Low voltage"},
        {"0x01","Неисправность блока управления","Control unit fault"},
        {"0x02","Не удалось запустить","Start failed"},
        {"0x03","Потеря пламени","Flame lost"},
        {"0x04","Высокое напряжение","High voltage"},
        {"0x05","Пламя до розжига","Flame before ignition"},
        {"0x06","Перегрев отопителя","Heater overheated"},
        {"0x07","Блокировка отопителя","Heater locked"},
        {"0x08","Замыкание дозатора","Dosing pump short"},
        {"0x09","Замыкание нагнетателя","Blower short"},
        {"0x0A","Замыкание свечи или датчика пламени","Glow plug or flame sensor short"},
        {"0x0B","Замыкание помпы","Coolant pump short"},
        {"0x0C","Нет связи с климатической установкой","Climate control link lost"},
        {"0x0F","Нет сигнала конфигурации","No config signal"},
        {"0x11","Ошибка кодирования блока","Control unit coding fault"},
        {"0x12","Ошибка связи W-Bus","W-Bus link fault"},
        {"0x13","Замыкание реле вентилятора салона","Cabin fan relay short"},
        {"0x14","Замыкание датчика температуры","Temperature sensor short"},
        {"0x15","Заклинивание нагнетателя","Blower jammed"},
        {"0x19","Замыкание системы розжига","Ignition circuit short"},
        {"0x1A","Замыкание датчика пламени","Flame sensor short"},
        {"0x23","Блокировка после столкновения","Crash lockout"},
        {"0x24","Низкий уровень топлива","Low fuel"},
        {"0x25","Замыкание подогрева топлива","Fuel preheater short"},
        {"0x27","Нарушена масса блока","Control unit ground fault"},
        {"0x28","Низкое напряжение бортовой сети","Low supply voltage"},
        {"0x29","Топливо не прокачано","Fuel not primed"},
        {"0x2A","Ошибка радиосообщения","Radio message error"},
        {"0x2B","Не настроен Telestart","Telestart not configured"},
        {"0x33","Неверный сигнал пламени","Invalid flame signal"},
        {"0x57","Перегрев датчика ОЖ","Coolant sensor overheated"},
        {"0x5F","Аварийное охлаждение","Emergency cooling"},
        {"0x83","Потеря пламени","Flame lost"},
        {"0x84","Низкое напряжение","Low voltage"},
        {"0x85","Пламя после выключения","Flame after shutdown"},
        {"0x87","Постоянная блокировка","Permanent lockout"},
        {"0x88","Неисправность топливного насоса","Fuel pump fault"},
        {"0x89","Обрыв цепи нагнетателя","Blower open circuit"},
        {"0x8A","Обрыв цепи свечи или датчика пламени","Glow plug or flame sensor open"},
        {"0x8B","Обрыв цепи помпы","Coolant pump open circuit"},
    };
    for(auto& entry:table)
        if(code==entry.id) return code+" ("+(sms?entry.en:entry.ru)+")";
    return code+(sms?" (unknown code)":" (нет расшифровки)");
}

// Only annotate fault fields. Phase, flags, state and raw W-Bus bytes are unrelated.
inline string annotate(string text,bool sms){
    for(auto marker:{"fault=","AUTO "}) {
        auto pos=text.find(marker);
        if(pos==string::npos) continue;
        pos+=string(marker).size();
        if(text.compare(pos,2,"0x")==0)
            text.replace(pos,4,describe(text.substr(pos,4),sms));
    }
    for(string id:{"LOW_VOLT","IGNITION"}){
        auto pos=text.find(id);
        if(pos!=string::npos) text.replace(pos,id.size(),describe(id,sms));
    }
    return text;
}
}
