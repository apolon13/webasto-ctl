"""Bridge Rightech to a wired MOCK board. Requires pyserial and paho-mqtt 2.x."""
import argparse
import hmac
import json
from pathlib import Path
import queue
import re
import ssl
import time

import paho.mqtt.client as mqtt
import serial

main = Path(__file__).resolve().parents[1] / "main"


def config(path):
    return dict(re.findall(r'constexpr char (\w+)\[\]\s*=\s*"([^"]*)"', (main / path).read_text()))


def valid(message, base):
    if message.retain or not re.fullmatch(rb"[A-Za-z0-9 +]{1,64}", message.payload):
        return False
    cmd = message.payload.upper()
    if message.dup and cmd != b"STOP":
        return False
    if message.topic == base + "web/cmd":
        return cmd in (b"WEB ON", b"WEB OFF", b"WEB STATUS")
    return message.topic == base + "v2/cmd" and cmd.split(b" ")[0] not in (
        b"PHONE", b"CONFIRM", b"PING", b"HELLO", b"BRIDGE")


def signed(key, challenge, command):
    tag = hmac.digest(key, challenge + b" " + command, "sha256")[:16].hex().encode()
    return b"@" + tag + b" " + command + b"\n"


def run(port):
    cfg = config("settings.hpp")
    key = config("bridge_key.hpp")["bridgeKey"].encode()
    base = cfg["base"]
    if cfg["host"] != "mqtts://dev.rightech.io:8883" or not all(cfg[k] for k in ("client","user","password")):
        raise SystemExit("Check local Rightech settings")
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=cfg["client"], clean_session=True)
    client.username_pw_set(cfg["user"], cfg["password"])
    client.tls_set_context(ssl.create_default_context())
    commands = queue.PriorityQueue(12)

    def connected(c, userdata, flags, reason, properties):
        if reason.is_failure:
            print("MQTT refused", reason, flush=True)
            return
        c.subscribe([(base+"v2/cmd", 1), (base+"web/cmd", 1)])

    def subscribed(c, userdata, mid, reasons, properties):
        if len(reasons)!=2 or any(r.is_failure for r in reasons):
            print("Subscription rejected", flush=True)
            c.disconnect()
            return
        print("MQTT subscribed", flush=True)

    def received(c, userdata, message):
        if valid(message, base):
            try:
                commands.put_nowait((message.payload.upper()!=b"STOP",time.monotonic(),message.payload))
            except queue.Full:
                print("Bridge queue full", flush=True)

    client.on_connect, client.on_subscribe, client.on_message = connected, subscribed, received
    topics = {b"state":"v2/state", b"event":"v2/event", b"reply":"v2/reply", b"web":"web/reply"}

    def read():
        line = port.readline().strip()
        if line.startswith(b"RELAY ") and client.is_connected():
            _, kind, payload = line.split(b" ",2)
            if kind in topics:
                if kind==b"state" and json.loads(payload).get("mock") is not True:
                    raise SystemExit("Expected MOCK")
                client.publish(base+topics[kind],payload,qos=1,retain=False)
                if kind==b"web":
                    print(payload.decode(),flush=True)
        return line

    def send(command):
        port.write(b"BRIDGE\n")
        deadline=time.monotonic()+1.5
        while time.monotonic()<deadline:
            match=re.fullmatch(rb"BRIDGE MOCK ([0-9a-f]{32})",read())
            if match:
                port.write(signed(key,match[1],command))
                return
        raise SystemExit("No MOCK challenge. Check firmware and modem disconnection.")

    # Verify a wired mock before claiming the device client ID on Rightech.
    time.sleep(2)
    port.reset_input_buffer()
    send(b"HELLO")
    deadline=time.monotonic()+3
    while read()!=b"BRIDGE READY":
        if time.monotonic()>=deadline:
            raise SystemExit("MOCK handshake failed")
    print("MOCK verified",flush=True)
    client.connect("dev.rightech.io",8883,keepalive=30)
    client.loop_start()
    try:
        heartbeat=0
        last_stop=0
        while True:
            read()
            if not client.is_connected():
                continue
            if time.monotonic()>=heartbeat:
                send(b"PING")
                heartbeat=time.monotonic()+8
            try:
                normal, queued, body=commands.get_nowait()
            except queue.Empty:
                continue
            if not normal:
                last_stop=queued
            if normal and (queued<last_stop or time.monotonic()-queued>3):
                continue
            send(body)
    finally:
        client.disconnect()
        client.loop_stop()


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    args=parser.parse_args()
    with serial.Serial(args.port,115200,timeout=.1,write_timeout=1,exclusive=True) as usb:
        run(usb)
