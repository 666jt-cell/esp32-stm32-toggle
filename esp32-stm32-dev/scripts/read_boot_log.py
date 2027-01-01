#!/usr/bin/env python3
"""Reset ESP32-S3 via CH340 RTS and capture boot logs (default COM3, 115200, 6s)."""

import argparse
import sys
import time


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-p", "--port", default="COM3", help="serial port, e.g. COM3")
    parser.add_argument("-b", "--baud", type=int, default=115200)
    parser.add_argument("-s", "--seconds", type=float, default=6.0)
    parser.add_argument("--no-reset", action="store_true", help="do not pulse RTS to reset")
    args = parser.parse_args()

    try:
        import serial
    except ImportError:
        sys.exit(
            "pyserial is missing; run this script with the ESP-IDF venv python: "
            r"C:\Espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe"
        )

    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.2)
    except Exception as exc:  # noqa: BLE001
        sys.exit(f"cannot open {args.port}: {exc}")

    try:
        if not args.no_reset:
            # CH340 on the breadboard: RTS drives EN, pulse it to reboot into flash.
            ser.setDTR(False)
            ser.setRTS(True)
            time.sleep(0.15)
            ser.setRTS(False)

        deadline = time.time() + args.seconds
        buf = bytearray()
        while time.time() < deadline:
            chunk = ser.read(4096)
            if chunk:
                buf.extend(chunk)
        sys.stdout.write(buf.decode("utf-8", "replace"))
        sys.stdout.flush()
    finally:
        ser.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
