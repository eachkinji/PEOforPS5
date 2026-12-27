"""Read-only PEO log recorder for the local PS5 MCP. No PS5 writes or debug calls."""
import argparse
import base64
from collections import deque
from datetime import datetime
from html import escape
import http.client
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1] / "build" / "ps5_monitor"
FILES = ("loader.log", "resident.log")
FRAMEWORK = "/data/fruitbasket/phoned/phoned.log"
FRAMEWORK_EVENT = re.compile(
    r"^\d\d:\d\d:\d\d (?:crash guard:|notified: FruitBasket is ready|game \d+(?: found| gone|: not hooked))")
GAME = re.compile(r"\bPPSA38500\b|\bPEO(?:_PS5)?\b|/data/peo/", re.I)


def now():
    return datetime.now().astimezone().isoformat(timespec="milliseconds")


def redact(line):
    return re.sub(r'(?i)(\b(?:web_ui_token|token|password|authorization)\b[" ]*[:=]\s*[" ]*)(?:Bearer )?[^"\s&,]+',
                  r"\1[redacted]", line)


class MCP:
    def __init__(self):
        self.headers = {"Accept": "application/json, text/event-stream",
                        "Content-Type": "application/json"}
        self.counter = 0
        self.request("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                    "clientInfo": {"name": "PEO-log-reader", "version": "1"}})
        self.request("notifications/initialized", {}, notify=True)

    def request(self, method, params, notify=False):
        self.counter += 1
        msg = {"jsonrpc": "2.0", "method": method, "params": params}
        if not notify:
            msg["id"] = self.counter
        conn = http.client.HTTPConnection("127.0.0.1", 19113, timeout=5)
        try:
            conn.request("POST", "/mcp", json.dumps(msg), self.headers)
            resp = conn.getresponse()
            if not 200 <= resp.status < 300:
                raise ConnectionError(f"MCP HTTP {resp.status}")
            if session := resp.getheader("Mcp-Session-Id"):
                self.headers["Mcp-Session-Id"] = session
            if notify:
                return
            if "text/event-stream" in resp.getheader("Content-Type", ""):
                for line in resp:
                    if line.startswith(b"data:"):
                        obj = json.loads(line[5:])
                        if obj.get("id") == self.counter:
                            break
                else:
                    raise ConnectionError("MCP stream closed")
            else:
                obj = json.load(resp)
            if "error" in obj or obj.get("id") != self.counter:
                raise ConnectionError(f"MCP {method} failed")
            return obj["result"]
        finally:
            conn.close()

    def call(self, name, **args):
        if (name not in {"files_list", "files_stat", "files_read", "engine_events_recent", "logs_recent"} or
                (name == "files_list" and args.get("path") != "/data/peo") or
                (name == "files_stat" and args.get("path") != FRAMEWORK) or
                (name == "files_read" and args.get("path") not in {FRAMEWORK, *("/data/peo/" + f for f in FILES)})):
            raise PermissionError("Only PEO logs, FruitBasket host log and read-only events are permitted")
        res = self.request("tools/call", {"name": name, "arguments": args})
        if res.get("isError"):
            raise RuntimeError(f"{name} unavailable")
        return json.loads(res["content"][-1]["text"])


class Recorder:
    def __init__(self, root):
        self.root = root
        self.meta = {}
        self.paths = {}
        self.last = {}
        self.partial = {}
        self.identity = {}
        self.tail = {k: deque(maxlen=12) for k in FILES}
        self.seen = deque(maxlen=4096)
        self.tick = 0
        self.errors = {}
        self.last_event = None
        self.last_event_ms = None
        self.framework_meta = None
        self.framework_lines = deque(maxlen=6)

    def write(self, source, value):
        with (self.root / "timeline.log").open("a", encoding="utf-8") as fp:
            fp.write(f"{now()} [{source}] {redact(value)}\n")

    def read(self, client, name, size, offset):
        data = bytearray()
        while offset < size:
            result = client.call("files_read", path=FRAMEWORK if name == FRAMEWORK else "/data/peo/" + name, offset=offset,
                                 max_bytes=min(size - offset, 131072))
            if result["encoding"] == "utf-8":
                chunk = result["text"].encode()
            else:
                chunk = base64.b64decode(result.get("base64") or result["data"], validate=True)
            if not chunk or result["offset"] != offset:
                raise RuntimeError("file changed while reading")
            offset += len(chunk)
            data.extend(chunk)
        return bytes(data)

    def framework(self, client):
        info = client.call("files_stat", path=FRAMEWORK)
        size = info["size"]
        meta = (size, info["mtime"])
        if self.framework_meta == meta and self.tick % 120:
            return
        # The framework appends across boots. Keep only lifecycle and crash guard records.
        start = max(0, size - 65536)
        lines = self.read(client, FRAMEWORK, size, start).split(b"\n")[:-1]
        for raw in lines:
            line = raw.decode("utf-8", "replace").strip()
            if not FRAMEWORK_EVENT.match(line) or ("PPSA" in line and "PPSA38500_" not in line):
                continue
            key = ("fruitbasket", line)
            if key in self.seen:
                continue
            self.seen.append(key)
            self.framework_lines.append(redact(line))
            self.write("FruitBasket", line)
        self.framework_meta = meta

    def files(self, client):
        entries = {item["name"]: item for item in client.call("files_list", path="/data/peo")["entries"]}
        for name in FILES:
            entry = entries.get(name)
            if not entry:
                if self.meta.pop(name, None):
                    self.write(name, "文件消失，保留上次归档")
                self.paths.pop(name, None)
                self.last.pop(name, None)
                self.identity.pop(name, None)
                self.tail[name].clear()
                continue
            size, mtime = meta = entry["size"], entry["mtime"]
            previous = self.meta.get(name)
            if previous == meta and self.tick % (20 if size <= 131072 else 600):
                continue
            path = self.paths.get(name)
            # Re-read small files fully. On large files verify the old tail before appending.
            start = 0
            if previous and size > previous[0] > 131072 and self.tick % 600:
                with path.open("rb") as fp:
                    fp.seek(previous[0] - 4096)
                    overlap = fp.read()
                if overlap == self.read(client, name, previous[0], previous[0] - len(overlap)):
                    start = previous[0]
            data = self.read(client, name, size, start)
            if not start and previous and size >= previous[0]:
                if data.startswith(path.read_bytes()):
                    start, data = previous[0], data[previous[0]:]
                    if not data:
                        self.meta[name] = meta
                        continue
            if not start:
                stamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
                path = self.root / f"{stamp}-{name}"
                path.touch(exist_ok=False)
                self.paths[name] = path
                self.partial[name] = b""
                self.identity[name] = {}
                self.tail[name].clear()
                self.last[name] = ""
                self.write(name, f"归档 {path.name} mtime={mtime} size={size}")
            with path.open("ab") as fp:
                fp.write(data)
            self.meta[name] = meta
            lines = (self.partial[name] + data).split(b"\n")
            self.partial[name] = lines.pop()
            for raw in lines:
                line = redact(raw.rstrip(b"\r").decode("utf-8", "replace"))
                if version := re.match(r"^(?:=== |\[)PEO (v[\d.]+)", line):
                    self.identity[name]["version"] = version[1]
                if pid := re.search(r"(?:PPSA38500|eboot\.bin) PID=(\d+)", line):
                    self.identity[name]["pid"] = int(pid[1])
                self.write(name, line)
                self.tail[name].append(line[:512])
                self.last[name] = line

    def same_run(self):
        a, b = (self.identity.get(name, {}) for name in FILES)
        if any(a[k] != b[k] for k in a.keys() & b.keys()):
            return False
        if "pid" in a and "pid" in b and "version" in a and "version" in b:
            return True
        return None

    def events(self, client, source, history):
        if source == "engine":
            rows = client.call("engine_events_recent", limit=2000 if history else 300,
                               minutes=240 if history else 2)["events"]
        else:
            rows = client.call("logs_recent", level="warn", minutes=240 if history else 2,
                               limit=500 if history else 100)["lines"]
        for record in rows:
            msg = record["msg"]
            stamp = record.get("ts") or record.get("ts_ms")
            key = (source, stamp, record["seq"])
            titles = re.findall(r"\b(?:PPSA|CUSA)\d+\b", msg, re.I)
            if (titles and "PPSA38500" not in titles) or not GAME.search(msg) or key in self.seen:
                continue
            self.seen.append(key)
            self.write(source, f"ts_ms={stamp} seq={record['seq']} {record['level']} {msg}")
            if source == "engine" and "[game]" in msg:
                self.last_event = redact(msg)
                self.last_event_ms = stamp

    def status(self, state):
        result = dict(state=state, pid=os.getpid(), observed=now(), polls=self.tick,
                      files={k: v.name for k, v in self.paths.items()}, latest=self.last,
                      identity=self.identity, same_run=self.same_run(), fruitbasket=list(self.framework_lines),
                      game_event=self.last_event, event_ms=self.last_event_ms, errors=self.errors)
        tmp = self.root / "status.tmp"
        tmp.write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
        os.replace(tmp, self.root / "status.json")
        self.dashboard(result)

    def dashboard(self, result):
        # Local file only. All external text is escaped and there is no web server.
        active = result["state"] == "running"
        health = ("正在重连" if self.errors else "监视中") if active else "已停止"
        check = {True: "两份日志版本及进程号一致", False: "日志来自不同运行，勿合并判断",
                 None: "等待两份日志的版本和进程号"}[result["same_run"]]
        panels = []
        for name, label in zip(FILES, ("ELF 启动", "游戏内记录")):
            info = self.identity.get(name, {})
            detail = f"{info.get('version', '版本未知')} · PID {info.get('pid', '未知')}"
            text = "\n".join(self.tail[name]) or "等待日志"
            link = f'<a href="{self.paths[name].name}">{name}</a>' if name in self.paths else name
            panels.append(f'<section><h2>{label}　{escape(detail)}</h2>{link}<pre>{escape(text)}</pre></section>')
        latest = self.last_event or "尚无游戏事件"
        framework = "\n".join(self.framework_lines) or "等待框架记录"
        when = (datetime.fromtimestamp(self.last_event_ms / 1000).strftime("%m-%d %H:%M:%S")
                if self.last_event_ms else "")
        refresh = '<meta http-equiv="refresh" content="3">' if active else ""
        page = f"""<!doctype html><html lang="zh-CN"><meta charset="utf-8">{refresh}
<meta name="viewport" content="width=device-width,initial-scale=1"><title>PEO · PS5 日志</title>
<style>
body{{background:#0d141d;color:#dae5f0;font:15px/1.6 system-ui;margin:4vw auto;width:92vw;max-width:1480px}}
section{{background:#161f2c;padding:18px;border-radius:10px;min-width:0;margin:14px 0}}
h1,h2{{margin:0}} h2{{font-size:18px}} b,a{{color:#81ddcf}} p{{color:#afc4d7}}
pre{{white-space:pre-wrap;overflow-wrap:anywhere;font:14px/1.6 Consolas,monospace}}
strong{{color:#faca88}}@media(min-width:900px){{main{{display:grid;grid-template-columns:1fr 1fr;gap:16px}}}}
</style><h1>PEO　PS5 日志</h1><p><b id="state">{health}</b>　最近采集 {result['observed']}　
{self.tick} 轮　<a href="timeline.log">完整时间线</a></p>
<strong>{check}</strong>　{escape(' · '.join(self.errors.values()))}
<section><h2>最近的游戏事件　{when}</h2><pre>{escape(latest)}</pre></section>
<section><h2>FruitBasket 启动与崩溃保护</h2><pre>{escape(framework)}</pre>
<p>出现连续两次崩溃保护后，先重启整台 PS5。此处会保留重启前的历史记录。</p></section>
<main>{''.join(panels)}</main><p>每 3 秒刷新。采集时间来自电脑，游戏事件按主机服务的时间显示。仅凭退出信号无法判断原因。</p>
<script>if ({int(active)} && Date.now()-Date.parse("{result['observed']}")>15000)
document.getElementById("state").textContent="采集中断，请核对监视器状态"</script></html>"""
        temp = self.root / "monitor.tmp"
        temp.write_text(page, encoding="utf-8")
        os.replace(temp, self.root / "monitor.html")

    def run(self):
        client = None
        self.write("watch", "开始监视，首次读取含已有文件和历史事件")
        history = {"engine", "warnings"}
        try:
            while not (self.root / "stop").exists():
                before = time.monotonic()
                for source in ("files", "engine", "warnings", "fruitbasket"):
                    if source != "files" and self.tick % 4:
                        continue
                    try:
                        client = client or MCP()
                        if source == "files":
                            self.files(client)
                        elif source == "fruitbasket":
                            self.framework(client)
                        else:
                            self.events(client, source, source in history)
                            history.discard(source)
                        if self.errors.pop(source, None):
                            self.write(source, "已恢复")
                    except (OSError, http.client.HTTPException, ValueError, RuntimeError, KeyError, IndexError, TypeError) as exc:
                        msg = f"{type(exc).__name__} {exc}" if isinstance(exc, (ConnectionError, RuntimeError)) else type(exc).__name__
                        if self.errors.get(source) != msg:
                            self.errors[source] = msg
                            self.write(source, f"{msg}，自动重试")
                        if source != "files":
                            history.add(source)
                        if not isinstance(exc, RuntimeError):
                            client = None
                self.tick += 1
                if self.tick % 4 == 1 or self.errors:
                    try:
                        self.status("running")
                    except PermissionError:
                        # A Windows viewer may temporarily hold the file open.
                        pass
                delay = 3 if self.errors.get("files") else 0.5
                time.sleep(max(0.05, delay - (time.monotonic() - before)))
        finally:
            self.write("watch", "监视结束")
            self.status("stopped")


def lock(fp):
    try:
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(fp.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(fp, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return True
    except OSError:
        return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("run", "start", "stop", "status"))
    action = parser.parse_args().action
    ROOT.mkdir(parents=True, exist_ok=True)
    with (ROOT / "watch.lock").open("a+b") as fp:
        active = not lock(fp)
        if action == "run" and not active:
            (ROOT / "stop").unlink(missing_ok=True)
            Recorder(ROOT).run()
            return
        if action == "stop" and active:
            (ROOT / "stop").touch()
            print("已请求监视器停止")
            return
        if action == "status" or active or action == "stop":
            print("监视中" if active else "监视器已停止")
            status = ROOT / "status.json"
            if status.exists():
                print(status.read_text(encoding="utf-8"))
            return
    with (ROOT / "watcher.log").open("ab") as log:
        options = ({"creationflags": subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP}
                   if os.name == "nt" else {"start_new_session": True})
        child = subprocess.Popen([sys.executable, "-X", "utf8", str(Path(__file__).resolve()), "run"],
                                 stdin=subprocess.DEVNULL, stdout=log, stderr=log, **options)
        print(f"监视器 PID={child.pid}，记录保存在 {ROOT}")


if __name__ == "__main__":
    main()
