#!/usr/bin/env python3
"""ESP32-C3 BLE Dongle 本機 Web GUI 伺服器與序列埠橋接層。"""

import argparse
import json
import os
import queue
import signal
import sys
import threading
import time
import webbrowser
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    print("找不到 pyserial 套件，請先安裝或使用 gui/run.sh 啟動。", file=sys.stderr)
    sys.exit(1)

GUI_DIR = Path(__file__).resolve().parent

STATIC_FILES = {
    "/": ("index.html", "text/html; charset=utf-8"),
    "/index.html": ("index.html", "text/html; charset=utf-8"),
    "/style.css": ("style.css", "text/css; charset=utf-8"),
    "/app.js": ("app.js", "application/javascript; charset=utf-8"),
}

IGNORED_PORT_SUBSTRS = (
    "Bluetooth-Incoming-Port",
    "debug-console",
    "wlan-debug",
)


def list_available_ports() -> list[dict]:
    """列出可用序列埠並標註推薦的 ESP32-C3 USB JTAG 埠。"""
    items = []
    for p in list_ports.comports():
        dev = p.device or ""
        if any(s in dev for s in IGNORED_PORT_SUBSTRS):
            continue
        desc = p.description or ""
        hwid = p.hwid or ""
        recommended = ("303A" in hwid.upper()) or ("USB JTAG" in desc.upper())
        items.append({
            "device": dev,
            "description": desc,
            "hwid": hwid,
            "recommended": recommended,
        })

    items.sort(key=lambda x: (not x["recommended"], x["device"]))
    return items


class SerialBridge:
    """管理單一序列埠連線並將資料行廣播給所有 SSE 訂閱者。"""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._ser: serial.Serial | None = None
        self._port: str | None = None
        self._baud: int = 115200
        self._stop_event = threading.Event()
        self._rx_thread: threading.Thread | None = None

        self._subs_lock = threading.Lock()
        self._subs: list[queue.Queue] = []

    def subscribe(self) -> queue.Queue:
        q: queue.Queue = queue.Queue(maxsize=512)
        with self._subs_lock:
            self._subs.append(q)
        return q

    def unsubscribe(self, q: queue.Queue) -> None:
        with self._subs_lock:
            if q in self._subs:
                self._subs.remove(q)

    def broadcast(self, payload: dict) -> None:
        with self._subs_lock:
            subs = list(self._subs)
        for q in subs:
            try:
                q.put_nowait(payload)
            except queue.Full:
                try:
                    q.get_nowait()
                    q.put_nowait(payload)
                except Exception:
                    pass

    def get_state(self) -> dict:
        with self._lock:
            connected = self._ser is not None and self._ser.is_open
            return {
                "connected": connected,
                "port": self._port if connected else None,
                "baud": self._baud,
            }

    def connect(self, port: str, baud: int = 115200) -> dict:
        if not port:
            raise ValueError("請指定序列埠路徑")

        self.disconnect(quiet=True)

        ser = serial.Serial()
        ser.port = port
        ser.baudrate = baud
        ser.timeout = 0.1
        ser.dtr = False
        ser.rts = False
        ser.open()

        with self._lock:
            self._ser = ser
            self._port = port
            self._baud = baud
            self._stop_event.clear()
            self._rx_thread = threading.Thread(
                target=self._reader_loop, args=(ser,), daemon=True
            )
            self._rx_thread.start()

        self.broadcast({
            "type": "serial_connected",
            "port": port,
            "baud": baud,
        })

        threading.Thread(
            target=self._post_connect_init, args=(ser,), daemon=True
        ).start()

        return self.get_state()

    def _post_connect_init(self, expected_ser: serial.Serial) -> None:
        time.sleep(0.5)
        with self._lock:
            if self._ser is not expected_ser or not expected_ser.is_open:
                return
        for cmd in ("format json", "status", "txpwr"):
            try:
                self.send_cmd(cmd)
                time.sleep(0.06)
            except Exception:
                break

    def disconnect(self, quiet: bool = False) -> dict:
        with self._lock:
            ser = self._ser
            port = self._port
            rx_thread = self._rx_thread
            self._ser = None
            self._port = None
            self._rx_thread = None
            self._stop_event.set()

        if rx_thread is not None and rx_thread.is_alive():
            rx_thread.join(timeout=1.0)

        if ser is not None:
            try:
                if ser.is_open:
                    ser.close()
            except Exception:
                pass

        if not quiet and port is not None:
            self.broadcast({
                "type": "serial_disconnected",
                "port": port,
            })

        return self.get_state()

    def send_cmd(self, cmd: str) -> None:
        clean = cmd.strip("\r\n")
        if not clean:
            return
        with self._lock:
            if self._ser is None or not self._ser.is_open:
                raise RuntimeError("序列埠尚未連線")
            self._ser.write((clean + "\r\n").encode("utf-8"))
            self._ser.flush()

        self.broadcast({
            "type": "tx_cmd",
            "cmd": clean,
        })

    def _reader_loop(self, ser: serial.Serial) -> None:
        buf = bytearray()
        while not self._stop_event.is_set():
            try:
                if not ser.is_open:
                    break
                chunk = ser.read(1024)
                if not chunk:
                    continue
                buf.extend(chunk)
                while b"\n" in buf:
                    idx = buf.index(b"\n")
                    raw_bytes = bytes(buf[:idx])
                    del buf[: idx + 1]
                    line = raw_bytes.decode("utf-8", errors="replace").rstrip("\r")
                    if not line:
                        continue
                    self._handle_line(line)
            except serial.SerialException as exc:
                if not self._stop_event.is_set():
                    self.broadcast({
                        "type": "serial_error",
                        "message": str(exc),
                    })
                    threading.Thread(target=self.disconnect, daemon=True).start()
                break
            except Exception as exc:
                if not self._stop_event.is_set():
                    self.broadcast({
                        "type": "serial_error",
                        "message": str(exc),
                    })
                time.sleep(0.1)

    def _handle_line(self, line: str) -> None:
        if line.startswith("{"):
            try:
                obj = json.loads(line)
                if isinstance(obj, dict):
                    self.broadcast({
                        "type": "json",
                        "data": obj,
                        "raw": line,
                    })
                    return
            except json.JSONDecodeError:
                pass

        self.broadcast({
            "type": "raw",
            "raw": line,
        })

        # 若板子於開埠後重開並回到 text 模式，自動切換回 JSON 並同步狀態
        if line.startswith("[READY] BLE host synced"):
            threading.Thread(
                target=self._resync_json_mode, daemon=True
            ).start()

    def _resync_json_mode(self) -> None:
        time.sleep(0.05)
        for cmd in ("format json", "status", "txpwr"):
            try:
                self.send_cmd(cmd)
                time.sleep(0.06)
            except Exception:
                break


BRIDGE = SerialBridge()


class DongleRequestHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format: str, *args) -> None:
        # 靜默標準 HTTP 存取 log，保持終端整潔
        return

    def _send_json(self, status: int, payload: dict | list) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _read_json_body(self) -> dict:
        length = int(self.headers.get("Content-Length", "0"))
        if length <= 0 or length > 65536:
            return {}
        raw = self.rfile.read(length)
        return json.loads(raw.decode("utf-8"))

    def do_GET(self) -> None:
        parsed = urlparse(self.path)
        path = parsed.path

        if path in STATIC_FILES:
            filename, content_type = STATIC_FILES[path]
            file_path = GUI_DIR / filename
            if not file_path.is_file():
                self.send_error(HTTPStatus.NOT_FOUND, "File not found")
                return
            data = file_path.read_bytes()
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)
            return

        if path == "/api/ports":
            self._send_json(HTTPStatus.OK, {"ports": list_available_ports()})
            return

        if path == "/api/state":
            self._send_json(HTTPStatus.OK, BRIDGE.get_state())
            return

        if path == "/api/events":
            self._handle_sse()
            return

        self.send_error(HTTPStatus.NOT_FOUND, "Not found")

    def do_POST(self) -> None:
        parsed = urlparse(self.path)
        path = parsed.path

        try:
            body = self._read_json_body()
        except Exception as exc:
            self._send_json(HTTPStatus.BAD_REQUEST, {"ok": False, "error": f"JSON 解析失敗: {exc}"})
            return

        if path == "/api/serial/connect":
            port = str(body.get("port", "")).strip()
            baud = int(body.get("baud", 115200))
            try:
                state = BRIDGE.connect(port, baud)
                self._send_json(HTTPStatus.OK, {"ok": True, "state": state})
            except Exception as exc:
                self._send_json(HTTPStatus.BAD_REQUEST, {"ok": False, "error": str(exc)})
            return

        if path == "/api/serial/disconnect":
            state = BRIDGE.disconnect()
            self._send_json(HTTPStatus.OK, {"ok": True, "state": state})
            return

        if path == "/api/cmd":
            cmd = str(body.get("cmd", "")).strip()
            if not cmd:
                self._send_json(HTTPStatus.BAD_REQUEST, {"ok": False, "error": "指令不可為空"})
                return
            try:
                BRIDGE.send_cmd(cmd)
                self._send_json(HTTPStatus.OK, {"ok": True})
            except Exception as exc:
                self._send_json(HTTPStatus.BAD_REQUEST, {"ok": False, "error": str(exc)})
            return

        self._send_json(HTTPStatus.NOT_FOUND, {"ok": False, "error": "未知的 API 路徑"})

    def _handle_sse(self) -> None:
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", "text/event-stream; charset=utf-8")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Connection", "keep-alive")
        self.end_headers()

        sub_q = BRIDGE.subscribe()
        try:
            init_state = BRIDGE.get_state()
            init_event = {
                "type": "serial_connected" if init_state["connected"] else "serial_disconnected",
                "port": init_state["port"],
                "baud": init_state["baud"],
            }
            self.wfile.write(f"data: {json.dumps(init_event, ensure_ascii=False)}\n\n".encode("utf-8"))
            self.wfile.flush()

            while True:
                try:
                    msg = sub_q.get(timeout=15.0)
                    line = f"data: {json.dumps(msg, ensure_ascii=False)}\n\n"
                    self.wfile.write(line.encode("utf-8"))
                    self.wfile.flush()
                except queue.Empty:
                    self.wfile.write(b": ping\n\n")
                    self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass
        finally:
            BRIDGE.unsubscribe(sub_q)


class ReusableThreadingHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True


def main() -> int:
    parser = argparse.ArgumentParser(description="ESP32-C3 BLE Dongle Web GUI 伺服器")
    parser.add_argument("--host", default="127.0.0.1", help="監聽位址（預設 127.0.0.1）")
    parser.add_argument("--port", type=int, default=8765, help="HTTP 連接埠（預設 8765）")
    parser.add_argument("--no-browser", action="store_true", help="不要自動開啟瀏覽器")
    args = parser.parse_args()

    httpd = ReusableThreadingHTTPServer((args.host, args.port), DongleRequestHandler)
    url = f"http://{args.host}:{args.port}/"

    def shutdown_handler(_signum, _frame) -> None:
        BRIDGE.disconnect(quiet=True)
        threading.Thread(target=httpd.shutdown, daemon=True).start()

    signal.signal(signal.SIGINT, shutdown_handler)
    signal.signal(signal.SIGTERM, shutdown_handler)

    print(f"ESP32-C3 BLE Dongle GUI 已啟動：{url}")
    if not args.no_browser:
        threading.Timer(0.4, lambda: webbrowser.open(url)).start()

    try:
        httpd.serve_forever()
    finally:
        BRIDGE.disconnect(quiet=True)
        httpd.server_close()

    return 0


if __name__ == "__main__":
    sys.exit(main())
