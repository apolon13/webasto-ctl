"""Verify matching payloads between the firmware and the Rightech model."""
import json
import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
src = (root / "main/main.cpp").read_text()
cfg = json.loads((root / "rightech/box01.json").read_text())
model = json.loads((root / "rightech/WebastoBox.json").read_text())
_, params, commands = model["children"]
state, reply, event = params["children"]
payload = re.search(r'R"\((\{.*?\})\)"', src).group(1)
fields = set(re.findall(r'"(\w+)":', payload))
assert fields == set(cfg["arguments"])
assert {p["reference"] for p in state["children"]} == {"heater."+f for f in fields}
assert (state["reference"], reply["reference"], event["reference"]) == (cfg["state"], cfg["reply_topic"], cfg["events"])
assert len(commands["children"]) == len(cfg["commands"]) == 19
for item in commands["children"]:
    assert item["params"] == {"topic":cfg["topic"],"payload":cfg["commands"][item["name"]],"wait":cfg["reply_topic"]}
print("PASS: Rightech telemetry and action mappings")
