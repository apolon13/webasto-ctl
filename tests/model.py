"""Verify matching payloads between the firmware and the Rightech model."""
import json
import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
src = (root / "main/device.hpp").read_text()
cfg = json.loads((root / "rightech/box01.json").read_text())
model = json.loads((root / "rightech/WebastoBox.json").read_text())
_, params, commands = model["children"]
state, reply, event = params["children"]
payload = re.search(r'R"\((\{.*?\})\)"', src).group(1)
fields = set(re.findall(r'"(\w+)":', payload))
assert fields == set(cfg["arguments"])
assert {p["reference"] for p in state["children"]} == {"heater."+f for f in fields}
assert (state["reference"], reply["reference"], event["reference"]) == (cfg["state"], cfg["reply_topic"], cfg["events"])
def split_web(commands):
    control=commands["children"][-3:]
    assert [c["params"] for c in control] == [
        dict(topic="webasto/box01/web/cmd",payload="WEB "+s,wait="webasto/box01/web/reply")
        for s in ("ON","STATUS","OFF")]
    commands["children"]=commands["children"][:-3]

split_web(commands)
assert len(commands["children"]) == len(cfg["commands"]) == 19
for item in commands["children"]:
    assert item["params"] == {"topic":cfg["topic"],"payload":cfg["commands"][item["name"]],"wait":cfg["reply_topic"]}
assert len(fields)==40
assert cfg["topic"]=="webasto/box01/v2/cmd"
assert len({a["id"] for a in commands["children"]})==19
print("PASS: common MQTT model and web actions")

# Compare actual serialized output from both backend types.
import subprocess
import tempfile
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "contract")
    subprocess.run(["c++","-std=c++17","-Wall","-Wextra","-Werror","-Imain",
                    "tests/contract.cpp","-o",exe],cwd=root,check=True)
    fixtures = []
    for command in cfg["commands"].values():
        text = command.lower()
        packed = sum(ord(c) << (7*i) for i,c in enumerate(text))
        gsm = packed.to_bytes((7*len(text)+7)//8,"little")
        for dcs,size,data in [(0,len(text),gsm),(8,2*len(text),text.encode("utf-16-be"))]:
            fixtures.append(f"00000B915155214365F700{dcs:02x}00000000000000{size:02x}{data.hex()} {command}\n")
    mock,real = map(json.loads,subprocess.check_output([exe],input="".join(fixtures),text=True).splitlines())
    print("PASS: 19 Rightech commands decoded via GSM7 and UCS2, MOCK controller parity")
assert mock.keys()==real.keys()==fields
assert mock["mock"] and mock["valid"] and mock["power"]==0 and mock["detector"] is None
assert not real["mock"] and not real["valid"] and real["power"] is None and real["temp"] is None
for payload in (mock,real):
    for k,kind in cfg["arguments"].items():
        assert payload[k] is None or type(payload[k])=={"boolean":bool,"string":str,"number":int}[kind]
print("PASS: identical 40-field schema on MOCK and offline EUCD")
