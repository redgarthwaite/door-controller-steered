#!/usr/bin/env python3
import argparse
import time
import sys
from datetime import datetime

import serial


def main():
    parser = argparse.ArgumentParser(description="Capture serial output from ESP32")
    parser.add_argument("--port", required=True, help="Serial port (e.g. COM3)")
    parser.add_argument("--seconds", type=int, default=15, help="Capture duration")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate")
    args = parser.parse_args()

    try:
        ser = serial.Serial(args.port, args.baud, timeout=1)
    except serial.SerialException as e:
        print(f"Error opening {args.port}: {e}", file=sys.stderr)
        sys.exit(1)

    print(f"Capturing from {args.port} at {args.baud} baud for {args.seconds}s...")
    deadline = time.monotonic() + args.seconds

    try:
        while time.monotonic() < deadline:
            line = ser.readline()
            if line:
                ts = datetime.now().strftime("%H:%M:%S.%f")[:-3]
                text = line.decode("utf-8", errors="replace").rstrip()
                print(f"[{ts}] {text}")
    except KeyboardInterrupt:
        print("\nCapture interrupted.")
    finally:
        ser.close()


if __name__ == "__main__":
    main()
