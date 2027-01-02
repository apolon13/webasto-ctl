"""Local WebastoBox Wi-Fi OTA client. No credentials or proxy environment used."""
import argparse
import http.client
from pathlib import Path
import time


def request(path, body=None, bench=False):
    conn = http.client.HTTPConnection("192.168.4.1", timeout=135 if body else 6)
    headers = {"X-Box": "1", "Connection": "close"}
    if body:
        headers["Content-Type"] = "application/octet-stream"
        if bench:
            headers["X-Box-Bench"] = "disconnected"
    try:
        conn.request("POST" if body else "GET", path, body, headers)
        res = conn.getresponse()
        text = res.read().decode()
        if res.status != (202 if body else 200):
            raise SystemExit(f"HTTP {res.status} {text}")
        return text
    finally:
        conn.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", type=Path)
    parser.add_argument("--bench-disconnected", action="store_true",
                        help="Only on a test bench with no heater connected")
    parser.add_argument("--logs", action="store_true")
    args = parser.parse_args()
    version = request("/firmware")
    print(version)
    if args.logs:
        print(request("/logs"))
    if not args.image:
        return
    if not version.startswith("EUCD-ota.") or not version.endswith(" ready OTA"):
        raise SystemExit("Device is not ready for EUCD OTA")
    data = args.image.read_bytes()
    if not 1024 <= len(data) <= 0x1e0000 or data[0] != 0xe9 or data[48:57] != b"EUCD-ota.":
        raise SystemExit("Expected an EUCD OTA application .bin")
    start = time.monotonic()
    print(request("/ota", data, args.bench_disconnected))
    print(f"{len(data)} bytes in {time.monotonic()-start:.1f}s")
    print("After reboot and MQTT reconnection, reopen WEB ON and verify the version.")


if __name__ == "__main__":
    main()
