#!/usr/bin/env python3
"""ESP32-C3 BLE Dongle 電腦端互動式序列埠 CLI 工具。"""

import argparse
import glob
import sys
import threading
import time

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    print("找不到 pyserial 套件，請先執行安裝：pip install pyserial", file=sys.stderr)
    sys.exit(1)

try:
    import readline  # noqa: F401
except ImportError:
    pass


def detect_port() -> str | None:
    """自動偵測可能的 USB Serial / UART 序列埠。"""
    candidates = []
    for p in list_ports.comports():
        dev = p.device
        if any(k in dev for k in ("usbmodem", "usbserial", "ttyACM", "ttyUSB", "COM")):
            candidates.append(dev)

    if candidates:
        candidates.sort()
        return candidates[0]

    for pattern in ("/dev/cu.usbmodem*", "/dev/cu.usbserial*", "/dev/ttyACM*", "/dev/ttyUSB*"):
        matched = sorted(glob.glob(pattern))
        if matched:
            return matched[0]
    return None


def reader_loop(ser: serial.Serial, stop_event: threading.Event) -> None:
    """背景讀取並即時顯示 Dongle 輸出的事件與資料。"""
    while not stop_event.is_set():
        try:
            line = ser.readline()
            if line:
                text = line.decode("utf-8", errors="replace").rstrip("\r\n")
                print(f"\r{text}\n> ", end="", flush=True)
        except serial.SerialException as exc:
            if not stop_event.is_set():
                print(f"\n[序列埠中斷] {exc}", file=sys.stderr)
                stop_event.set()
            break
        except Exception as exc:
            if not stop_event.is_set():
                print(f"\n[讀取錯誤] {exc}", file=sys.stderr)
            time.sleep(0.1)


def main() -> int:
    parser = argparse.ArgumentParser(description="ESP32-C3 BLE Dongle USB 互動控制工具")
    parser.add_argument("-p", "--port", help="指定序列埠（例如 /dev/cu.usbmodem1101）")
    parser.add_argument("-b", "--baud", type=int, default=115200, help="鮑率（預設 115200）")
    args = parser.parse_args()

    port = args.port or detect_port()
    if not port:
        print("找不到可用的 USB 序列埠，請使用 -p 指定（例如 -p /dev/cu.usbmodem1101）", file=sys.stderr)
        return 1

    ser = serial.Serial()
    ser.port = port
    ser.baudrate = args.baud
    ser.timeout = 0.2
    ser.dtr = False
    ser.rts = False

    try:
        ser.open()
    except serial.SerialException as exc:
        print(f"無法開啟序列埠 {port}: {exc}", file=sys.stderr)
        return 1

    print(f"已連線至 {port} ({args.baud} bps)。輸入 'help' 查看 BLE Dongle 指令，輸入 'exit' 離開。")

    stop_event = threading.Event()
    rx_thread = threading.Thread(target=reader_loop, args=(ser, stop_event), daemon=True)
    rx_thread.start()

    try:
        while not stop_event.is_set():
            try:
                cmd = input("> ").strip()
            except EOFError:
                break
            if cmd in ("exit", "quit"):
                break
            if not cmd:
                continue
            ser.write((cmd + "\r\n").encode("utf-8"))
            ser.flush()
    except KeyboardInterrupt:
        print()
    finally:
        stop_event.set()
        rx_thread.join(timeout=1.0)
        ser.close()

    return 0


if __name__ == "__main__":
    sys.exit(main())
