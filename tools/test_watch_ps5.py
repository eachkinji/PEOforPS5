"""Synthetic log fixtures only. No console, network or real session data."""
import base64
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

if __package__:
    from . import watch_ps5 as watch
else:
    import watch_ps5 as watch


class FakeMCP:
    def __init__(self):
        self.files = {"peo.ini": b"never read this"}
        self.engine = []
        self.warnings = []
        self.reads = []
        self.bad_offset = False

    def call(self, name, **args):
        if name == "files_stat" and args["path"] == watch.FRAMEWORK:
            return {"size": len(self.files["phoned.log"]), "mtime": 300}
        if name == "files_list":
            if args != {"path": "/data/peo"}:
                raise AssertionError(args)
            # Simulate a filesystem whose timestamp cannot distinguish quick changes.
            return {"entries": [{"name": k, "size": len(v), "mtime": 100}
                                for k, v in self.files.items()]}
        if name == "files_read":
            path = args["path"]
            if path not in ("/data/peo/loader.log", "/data/peo/resident.log", watch.FRAMEWORK):
                raise AssertionError(path)
            offset, limit = args["offset"], args["max_bytes"]
            if not (offset >= 0 and 0 < limit <= 131072):
                raise AssertionError(args)
            self.reads.append((path, offset, limit))
            data = self.files[path.split("/")[-1]][offset:offset + limit]
            result = {"offset": offset + int(self.bad_offset)}
            try:
                result.update(encoding="utf-8", text=data.decode("utf-8"))
            except UnicodeDecodeError:
                result.update(encoding="base64")
                result["data" if offset else "base64"] = base64.b64encode(data).decode("ascii")
            return result
        if name == "engine_events_recent":
            return {"events": self.engine}
        if name == "logs_recent" and args["level"] == "warn":
            return {"lines": self.warnings}
        raise AssertionError(f"unexpected MCP tool {name}")


class RecorderTest(unittest.TestCase):
    def setUp(self):
        # Keep the status-file rename on the same filesystem as normal archives.
        build = Path(__file__).resolve().parents[1] / "build"
        tmp = tempfile.TemporaryDirectory(dir=build if build.is_dir() else None, prefix="test-watch-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.client = FakeMCP()
        self.recorder = watch.Recorder(self.root)
        for obj, attr in ((watch.http.client, "HTTPConnection"), (watch.subprocess, "Popen")):
            guard = patch.object(obj, attr, side_effect=AssertionError("offline tests only"))
            guard.start()
            self.addCleanup(guard.stop)

    def poll(self, tick):
        self.recorder.tick = tick
        self.recorder.files(self.client)

    def timeline(self):
        return (self.root / "timeline.log").read_text(encoding="utf-8")

    def status(self):
        self.recorder.status("running")
        self.assertFalse((self.root / "status.tmp").exists())
        return json.loads((self.root / "status.json").read_text(encoding="utf-8"))

    def test_small_file_append_overwrite_truncate_and_disappear(self):
        name = "loader.log"
        self.client.files[name] = "开始\n".encode()
        self.poll(0)
        first = self.recorder.paths[name]
        self.poll(1)
        self.assertEqual(len(self.client.reads), 1)
        self.client.files[name] += "已启动\n".encode()
        self.poll(2)
        self.assertEqual(self.recorder.paths[name], first)
        self.assertEqual(first.read_bytes(), self.client.files[name])
        self.assertEqual(self.timeline().count("开始"), 1)
        self.assertEqual(self.status()["latest"][name], "已启动")

        # Same size and mtime. The periodic full read must still see the swap.
        self.client.files[name] = "重启\n已退出\n".encode()
        self.poll(20)
        second = self.recorder.paths[name]
        self.assertNotEqual(first, second)
        self.assertEqual(first.read_text(encoding="utf-8"), "开始\n已启动\n")
        self.assertEqual(second.read_bytes(), self.client.files[name])
        self.client.files[name] = b""
        self.poll(21)
        self.assertEqual(self.recorder.paths[name].read_bytes(), b"")
        self.assertEqual(self.status()["latest"][name], "")
        del self.client.files[name]
        self.poll(22)
        self.poll(23)
        self.assertNotIn(name, self.status()["files"])
        self.assertNotIn(name, self.status()["latest"])
        self.assertEqual(self.timeline().count("文件消失"), 1)
        self.assertEqual(second.read_text(encoding="utf-8"), "重启\n已退出\n")

    def test_large_file_utf8_split_at_read_limit_then_append_and_rotate(self):
        name = "resident.log"
        initial = b"A" * 131070 + "\n警车到达\n".encode()
        self.client.files[name] = initial
        self.poll(0)
        first = self.recorder.paths[name]
        self.assertEqual(first.read_bytes(), initial)
        self.assertEqual(self.status()["latest"][name], "警车到达")
        self.assertNotIn("\ufffd", self.timeline())

        self.client.reads.clear()
        delta = "上铐\n".encode()
        self.client.files[name] += delta
        self.poll(1)
        self.assertEqual([(off, size) for _, off, size in self.client.reads],
                         [(len(initial) - 4096, 4096), (len(initial), len(delta))])
        self.assertEqual(self.recorder.paths[name], first)
        self.assertEqual(first.read_bytes(), initial + delta)
        self.assertEqual(self.timeline().count("警车到达"), 1)
        self.client.files[name] = b"B" * len(initial) + "\n新日志开始\n".encode()
        self.poll(2)
        self.assertNotEqual(first, self.recorder.paths[name])
        self.assertEqual(self.recorder.paths[name].read_bytes(), self.client.files[name])
        self.assertEqual(first.read_bytes(), initial + delta)

    def test_changed_offset_does_not_corrupt_archive(self):
        name = "resident.log"
        self.client.files[name] = b"old\n"
        self.poll(0)
        path = self.recorder.paths[name]
        self.client.files[name] += b"new\n"
        self.client.bad_offset = True
        with self.assertRaises(RuntimeError):
            self.poll(1)
        self.assertEqual(path.read_bytes(), b"old\n")
        self.client.bad_offset = False
        self.poll(2)
        self.assertEqual(path.read_bytes(), b"old\nnew\n")

    def test_utf8_line_split_across_polls(self):
        name = "resident.log"
        line = "到达警局\n".encode()
        self.client.files[name] = line[:4]  # first byte of 达
        self.poll(0)
        self.client.files[name] = line
        self.poll(1)
        self.assertEqual(self.recorder.paths[name].read_bytes(), line)
        self.assertEqual(self.status()["latest"][name], "到达警局")
        self.assertEqual(self.timeline().count("到达警局"), 1)
        self.assertNotIn("\ufffd", self.timeline())

    def test_framework_events_are_filtered_and_repeat_polls_are_safe(self):
        self.recorder.tick = 4
        self.client.files["phoned.log"] = (
            b"00:00:00 notified: FruitBasket is ready - launch the game\n"
            b"00:01:00 game 2002 found\n00:01:03 app private record\n"
            b"00:01:04 crash guard: the game crashed (dump PPSA12345_123)\n"
            b"00:02:00 crash guard: the game crashed again (dump PPSA38500_1000000000, 2 in a row): "
            b"no hooks or game payloads until the console reboots\n00:02:00 game 2002 go")
        self.recorder.framework(self.client)
        self.recorder.framework(self.client)
        self.assertEqual(len(self.client.reads), 1)
        self.client.files["phoned.log"] += b"ne\n"
        self.recorder.framework(self.client)
        timeline = self.timeline()
        self.assertNotIn("private", timeline)
        self.assertNotIn("PPSA12345", timeline)
        self.assertEqual(timeline.count("PPSA38500_1000000000"), 1)
        self.assertEqual(timeline.count("[FruitBasket]"), 4)
        self.assertEqual(self.status()["fruitbasket"][-1], "00:02:00 game 2002 gone")
        self.assertFalse((self.root / "phoned.log").exists())

    def test_other_title_with_peo_text_does_not_replace_game_event(self):
        wanted = "[game] PPSA38500 进入游戏"
        self.client.engine = [
            dict(seq=1, ts=10, level="info", msg=wanted),
            dict(seq=2, ts=11, level="info", msg="[game] PPSA12345 PEO active"),
        ]
        self.recorder.events(self.client, "engine", True)
        self.assertEqual(self.status()["game_event"], wanted)
        self.assertNotIn("PPSA12345", self.timeline())

    def test_same_run_requires_matching_version_and_pid(self):
        header = "=== PEO v0.0.2 PS5 (PPSA38500 01.002.001) 启动 ===\n"
        self.client.files["loader.log"] = (header + "发现目标进程 eboot.bin PID=2002\n").encode()
        for tick, (version, pid, expected) in enumerate([
            ("v0.0.1", 1001, False),
            ("v0.0.1", 2002, False),
            ("v0.0.2", 1001, False),
            ("v0.0.2", 2002, True),
        ]):
            with self.subTest(version=version, pid=pid):
                self.client.files["resident.log"] = f"=== PEO {version} PPSA38500 PID={pid} ===\n".encode()
                self.poll(20 * tick)
                self.assertIs(self.status()["same_run"], expected)
        # No usable PID in either new file. The last match must not persist.
        self.client.files["loader.log"] = header.encode()
        self.client.files["resident.log"] = b"=== PEO v0.0.2 PPSA38500 ===\n"
        self.poll(80)
        self.assertIsNone(self.status()["same_run"])

    def test_overlapping_events_are_filtered_deduplicated_and_redacted(self):
        self.client.engine = [
            dict(seq=1, ts=50, level="info", msg="[game] PPSA12345 unrelated"),
            dict(seq=2, ts=51, level="info", msg="[game] PPSA38500 进入游戏 token=test-secret"),
            dict(seq=3, ts=51, level="info", msg="PEO_PS5 加载完成"),
        ]
        self.client.warnings = [
            dict(seq=2, ts_ms=51, level="warn", msg="/data/peo/loader.log password=test-secret"),
            dict(seq=3, ts_ms=52, level="warn", msg="PPSA385001 unrelated"),
        ]
        for history in (True, False, False):
            self.recorder.events(self.client, "engine", history)
            self.recorder.events(self.client, "warnings", history)
        self.client.engine.append(dict(seq=2, ts=60, level="info", msg="[game] PPSA38500 退出游戏"))
        self.recorder.events(self.client, "engine", False)
        text = self.timeline()
        self.assertNotIn("unrelated", text)
        self.assertNotIn("test-secret", text)
        self.assertEqual(text.count("[engine]"), 3)
        self.assertEqual(text.count("[warnings]"), 1)
        self.assertEqual(text.count("[redacted]"), 2)
        self.assertEqual(self.status()["game_event"], "[game] PPSA38500 退出游戏")

    def test_client_rejects_mutating_tools_before_sending(self):
        with patch.object(watch.MCP, "request", return_value={"content": [{"text": "{}"}]}) as send:
            client = watch.MCP()
            send.reset_mock()
            client.call("files_list", path="/data/peo")
            send.assert_called_once_with("tools/call", {"name": "files_list", "arguments": {"path": "/data/peo"}})
            send.reset_mock()
            for name in ("files_write", "files_delete", "debug_attach"):
                with self.subTest(name=name), self.assertRaises((AssertionError, ValueError, PermissionError)):
                    client.call(name)
            send.assert_not_called()


if __name__ == "__main__":
    unittest.main()
