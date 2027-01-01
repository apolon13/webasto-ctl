"""Generate JSON for the Rightech model Code tab."""
import json
from pathlib import Path

here = Path(__file__).parent
cfg = json.loads((here / "box01.json").read_text())
names = ["Симулятор", "Профиль W-Bus", "Режим", "Осталось, с", "Температура, °C",
         "Питание, мВ", "Блокировка", "Активная ошибка", "Последняя ошибка", "Запуски",
         "Номер события", "Сигнал CSQ", "Регистрация LTE", "Пламя", "Мощность, Вт",
         "Режим работы", "Текущий сбой", "Последний сбой", "Профиль", "Событие ESP32",
         "Ошибок в памяти", "Стенд"]

names[8] = "Первый код в памяти"
names[17] = "Ошибка в памяти"
names.extend(["Данные получены", "Код фазы", "Шаг", "Запрос догрева", "Цикл ESP32",
              "Датчик пламени, мОм", "Помпа, %", "Нагнетатель, %", "Накал, %",
              "Команда дозатора, код", "Подогрев топлива, Вт", "PTC, мОм", "Работа, мин",
              "Эксплуатация, мин", "Пуски прогрева", "Пуски догрева", "Маска компонентов",
              "Запрос прогрева"])

def group(key, name, children):
    return dict(id=key, name=name, active=True, type="subsystem", children=children)

def arg(key, name, kind, ref):
    return dict(id=key, name=name, active=True, type="argument", source="state",
                dataType=kind, reference=ref)

state = arg("heater", "Состояние WebastoBox", "object", cfg["state"])
state["children"] = [arg("wb-"+key, title, kind, "heater."+key)
                     for (key, kind), title in zip(cfg["arguments"].items(), names, strict=True)]
errors = ["Нет ошибок", "Низкое напряжение", "Сбой розжига", "Иной сбой"]
labels = {
    "modeid": ["Выключен", "Запуск", "Прогрев", "Вентиляция", "Продувка", "Неизвестно"],
    "faultid": errors, "recent": errors,
    "profile": ["Неизвестен", "SIM-COMBI", "SIM-HEAT"],
    "sim": ["Нет", "Симулятор"],
    "eventid": ["Перезапуск", "Прогрев", "Остановка", "Вентиляция", "Продление",
                "Очистка", "Разблокировка", "Смена режима", "Отказ", "Ответ SMS",
                "Сбой SMS", "Другое"],
}
labels["profile"].append("EUCD 3.3")
labels["modeid"].extend(["Догрев", "Пауза", "Блокировка", "Принята команда OFF"])
errors[2] = "Сбой розжига или потеря пламени"
errors.append("Нет данных")
for item in state["children"]:
    key = item["reference"].split(".")[-1]
    if key not in labels:
        continue
    levels = labels[key]
    item.update(decimalPlaces=0, levelEvent=key in ("modeid", "faultid", "eventid"),
                levels=dict(type="range", value=[
                    dict(name=name, color=("#BE4331" if (levels==errors and i) or
                         (key=="eventid" and i in (8,10)) else "#137968"),
                         value=dict(a=i-0.5 if i else "-Infinity",
                                    b=i+0.5 if i+1<len(levels) else "Infinity"))
                    for i, name in enumerate(levels)]))
params = group("params", "Телеметрия", [state,
    arg("wb-reply", "Ответ на команду", "string", cfg["reply_topic"]),
    arg("wb-event", "Журнал", "string", cfg["events"])])
commands = [dict(id="do-"+value.lower().replace(" ", "-"), name=name, active=True,
                 type="action", service="ric-gate", command="publish",
                 params=dict(topic=cfg["topic"], payload=value, wait=cfg["reply_topic"]))
            for name, value in cfg["commands"].items()]
for suffix,title in [("ON","Веб-пульт на 30 минут"),("STATUS","Статус веб-пульта"),("OFF","Выключить веб-пульт")]:
    commands.append(dict(id="do-web-"+suffix.lower(),name=title,active=True,type="action",
                         service="ric-gate",command="publish",
                         params=dict(topic="webasto/box01/web/cmd",payload="WEB "+suffix,
                                     wait="webasto/box01/web/reply")))
model = group("root", "WebastoBox", [
    dict(group("external-software-modules", "External software modules", []), copy=True),
    params, group("cmds", "Управление", commands)])
model.update(base="mqtt", description="ESP32 и A7670E · Общая модель MOCK и W-Bus EUCD")
(here / "WebastoBox.json").write_text(json.dumps(model, ensure_ascii=False, indent=2)+"\n")
