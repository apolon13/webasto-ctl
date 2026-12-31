"""Read-only W-Bus probe for Freelander 2 via an echoing FT232R KKL adapter."""
import argparse
from functools import reduce
from operator import xor
import time

import serial


def wake(port):
    if port.read(128):
        raise RuntimeError("Bus traffic detected before wake-up")
    port.baudrate = 400
    try:
        start = time.monotonic()
        port.write(bytes([0]))
        # 8E1: 10 low bits + one stop bit. Keep 400 baud for the whole byte.
        time.sleep(11 / 400)
        port.flush()
    finally:
        port.baudrate = 2400
    time.sleep(max(0, start + 0.050 - time.monotonic()))


def read_reply(port, request):
    port.write(request)
    raw = port.read(128)
    prefix, echo, frame = raw.partition(request)
    if prefix not in (b"", bytes([0])) or not echo:
        raise RuntimeError(f"Unexpected KKL echo or traffic: {raw.hex()}")
    if (len(frame) < 6 or frame[0] != 0x4F or frame[1] + 2 != len(frame)
            or frame[2] != (request[2] | 0x80) or frame[3] != request[3]
            or reduce(xor, frame)):
        raise RuntimeError(f"No valid reply to {request.hex()}: {raw.hex()}")
    return frame[4:-1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    args = parser.parse_args()
    port = serial.Serial(None, 2400, parity="E", timeout=.35,
                         write_timeout=.5, exclusive=True)
    port.dtr = port.rts = False
    port.port = args.port
    with port:
        wake(port)
        version = read_reply(port, bytes.fromhex("F4 03 51 0A AC"))
        name = read_reply(port, bytes.fromhex("F4 03 51 0B AD"))
        faults = read_reply(port, bytes.fromhex("F4 03 56 01 A0"))
        if len(version) != 1 or len(faults) != 1 + 2 * faults[0]:
            raise RuntimeError("Unexpected payload length")
        print(f"W-Bus {version[0] >> 4}.{version[0] & 15}", name.decode("ascii").strip())
        print("Faults:", faults[0], *(f"0x{x:02X}" for x in faults[1::2]))


if __name__ == "__main__":
    main()
