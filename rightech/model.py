"""Generate JSON for the Rightech model Code tab."""
import json
from pathlib import Path

here = Path(__file__).parent
cfg = json.loads((here / "box01.json").read_text())
names = ["Симулятор", "Профиль W-Bus", "Режим", "Осталось, с", "Температура, °C",
         "Питание, мВ", "Блокировка", "Активная ошибка", "Последняя ошибка", "Запуски",
         "Номер события", "Сигнал CSQ", "Регистрация LTE", "Пламя", "Мощность, Вт"]

def group(key, name, children):
    return dict(id=key, name=name, active=True, type="subsystem", children=children)

def arg(key, name, kind, ref):
    return dict(id=key, name=name, active=True, type="argument", source="state",
                dataType=kind, reference=ref)

state = arg("heater", "Состояние WebastoBox", "object", cfg["state"])
state["children"] = [arg("wb-"+key, title, kind, "heater."+key)
                     for (key, kind), title in zip(cfg["arguments"].items(), names, strict=True)]
params = group("params", "Телеметрия", [state,
    arg("wb-reply", "Ответ на команду", "string", cfg["reply_topic"]),
    arg("wb-event", "Журнал", "string", cfg["events"])])
commands = [dict(id="do-"+value.lower().replace(" ", "-"), name=name, active=True,
                 type="action", service="ric-gate", command="publish",
                 params=dict(topic=cfg["topic"], payload=value, wait=cfg["reply_topic"]))
            for name, value in cfg["commands"].items()]
model = group("root", "WebastoBox", [
    dict(group("external-software-modules", "External software modules", []), copy=True),
    params, group("cmds", "Управление", commands)])
model.update(base="mqtt", description="ESP32 и A7670E. Телеметрия LTE и управление симулятором W-Bus.")
(here / "WebastoBox.json").write_text(json.dumps(model, ensure_ascii=False, indent=2)+"\n")
