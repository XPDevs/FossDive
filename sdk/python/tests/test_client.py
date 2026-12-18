"""Unit tests for the FossDive Python client using a fake session binary."""

from __future__ import annotations

import json
import os
import shutil
import sys
import tempfile
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SDK_DIR = Path(__file__).resolve().parents[1]
if str(SDK_DIR) not in sys.path:
    sys.path.insert(0, str(SDK_DIR))

from fossdive import FossDive, FossDiveError  # noqa: E402

FIXTURE = Path(__file__).resolve().parent / "fixtures" / "fake_fossdive.py"


class ClientTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.fake = Path(self.tmp.name) / "fake-fossdive"
        shutil.copyfile(FIXTURE, self.fake)
        self.fake.chmod(0o755)
        self.log_path = Path(self.tmp.name) / "requests.jsonl"

    def make_client(self, **kwargs) -> FossDive:
        env = dict(kwargs.pop("env", {}))
        env.setdefault("FAKE_FOSSDIVE_LOG", str(self.log_path))
        kwargs.setdefault("env", env)
        if "binary" not in kwargs:
            kwargs["binary"] = str(self.fake)
        client = FossDive(**kwargs)
        self.addCleanup(lambda: _safe_close(client))
        return client

    def log_records(self):
        if not self.log_path.exists():
            return []
        return [
            json.loads(line)
            for line in self.log_path.read_text(encoding="utf-8").splitlines()
            if line.strip()
        ]

    def test_call_params_and_process_start(self) -> None:
        client = self.make_client()
        self.assertFalse(client.started)
        response = client.call(
            "screen_info",
            region={"x": 1, "y": 2, "width": 30, "height": 40},
            ignored=None,
            keep_false=False,
        )
        self.assertTrue(client.started)
        self.assertTrue(client.running)
        self.assertIsInstance(client.pid, int)
        self.assertEqual(response["success"], True)
        self.assertEqual(response["action"], "screen_info")
        self.assertEqual(
            response["received"],
            {"region": {"x": 1, "y": 2, "width": 30, "height": 40}, "keep_false": False},
        )
        self.assertEqual(response["pid"], client.pid)
        self.assertEqual(response["argv"], ["--session"])
        self.assertEqual(len(self.log_records()), 1)
        self.assertIsInstance(response["id"], int)

    def test_binary_from_env_and_extra_args(self) -> None:
        client = self.make_client(
            binary=None,
            env={"FOSSDIVE_BIN": str(self.fake)},
            args=["--virtual-cursor"],
        )
        response = client.call("screen_info")
        self.assertEqual(response["argv"], ["--session", "--virtual-cursor"])
        self.assertEqual(response["action"], "screen_info")

    def test_missing_binary(self) -> None:
        missing = os.path.join(self.tmp.name, "does-not-exist")
        client = self.make_client(binary=missing)
        with self.assertRaises(FossDiveError) as ctx:
            client.call("screen_info")
        self.assertEqual(ctx.exception.code, "BINARY_NOT_FOUND")
        self.assertFalse(client.started)

        client_env = self.make_client(binary=None, env={"FOSSDIVE_BIN": missing})
        with self.assertRaises(FossDiveError) as ctx:
            client_env.start()
        self.assertEqual(ctx.exception.code, "BINARY_NOT_FOUND")

    def test_failed_response_raises(self) -> None:
        client = self.make_client()
        with self.assertRaises(FossDiveError) as ctx:
            client.call("fail", code="NOPE", message="nope happened")
        error = ctx.exception
        self.assertEqual(error.code, "NOPE")
        self.assertEqual(error.message, "nope happened")
        self.assertEqual(error.action, "fail")
        self.assertIsInstance(error.request_id, int)
        self.assertEqual(error.response["success"], False)
        self.assertIn("NOPE", str(error))
        self.assertIn("nope happened", str(error))

    def test_convenience_methods(self) -> None:
        client = self.make_client()

        def check(call, action, expected):
            response = call()
            self.assertTrue(response["success"])
            self.assertEqual(response["action"], action)
            self.assertEqual(response["received"], expected)

        check(lambda: client.screenshot(output="/tmp/shot.png", quality=None, image_format="png"),
              "screenshot", {"output": "/tmp/shot.png", "image_format": "png"})
        check(lambda: client.screenshot(Path("/tmp/dir/shot.jpg"), max_width=800),
              "screenshot", {"output": "/tmp/dir/shot.jpg", "max_width": 800})
        check(lambda: client.screen_info(), "screen_info", {})
        check(lambda: client.displays(), "displays", {})
        check(lambda: client.cursor_position(), "cursor_position", {})
        check(lambda: client.mouse_move(10, 20), "mouse_move", {"x": 10, "y": 20})
        check(lambda: client.mouse_move_relative(-5, 6), "mouse_move_relative",
              {"dx": -5, "dy": 6})
        check(lambda: client.click(), "mouse_click", {"button": "left"})
        check(lambda: client.click(button="right", approval="ok"), "mouse_click",
              {"button": "right", "approval": "ok"})
        check(lambda: client.double_click(button="middle"), "mouse_double_click",
              {"button": "middle"})
        check(lambda: client.right_click(approval="menu"), "mouse_right_click",
              {"approval": "menu"})
        check(lambda: client.press_button("left", approval="hold"), "mouse_press",
              {"button": "left", "approval": "hold"})
        check(lambda: client.release_button("left"), "mouse_release", {"button": "left"})
        check(lambda: client.scroll("down", 3, approval="scroll"), "mouse_scroll",
              {"direction": "down", "amount": 3, "approval": "scroll"})
        check(lambda: client.drag(1, 2, 3, 4, duration_ms=150), "mouse_drag",
              {"x1": 1, "y1": 2, "x2": 3, "y2": 4, "button": "left", "duration_ms": 150})
        check(lambda: client.type_text("héllo 日本", approval="type"), "keyboard_type",
              {"text": "héllo 日本", "approval": "type"})
        check(lambda: client.key_press("ENTER"), "keyboard_press", {"key": "ENTER"})
        check(lambda: client.key_hold("SHIFT", approval="hold"), "keyboard_hold",
              {"key": "SHIFT", "approval": "hold"})
        check(lambda: client.key_release("SHIFT"), "keyboard_release", {"key": "SHIFT"})
        check(lambda: client.hotkey("CTRL+L", approval="focus"), "keyboard_hotkey",
              {"combo": "CTRL+L", "approval": "focus"})
        check(lambda: client.windows(), "windows", {})
        check(lambda: client.active_window(), "active_window", {})
        check(lambda: client.window_info(123), "window_info", {"window_id": 123})
        check(lambda: client.window_focus("0x10"), "window_focus", {"window_id": "0x10"})
        check(lambda: client.window_move(1, 40, 50), "window_move",
              {"window_id": 1, "x": 40, "y": 50})
        check(lambda: client.window_resize(1, 800, 600), "window_resize",
              {"window_id": 1, "width": 800, "height": 600})
        check(lambda: client.window_resize(2, width=640, height=480), "window_resize",
              {"window_id": 2, "width": 640, "height": 480})
        check(lambda: client.window_minimize(1), "window_minimize", {"window_id": 1})
        check(lambda: client.window_maximize(1), "window_maximize", {"window_id": 1})
        check(lambda: client.window_restore(1), "window_restore", {"window_id": 1})
        check(lambda: client.window_fullscreen(1), "window_fullscreen",
              {"window_id": 1, "fullscreen": True})
        check(lambda: client.window_fullscreen(1, fullscreen=False), "window_fullscreen",
              {"window_id": 1, "fullscreen": False})
        check(lambda: client.window_close(9), "window_close",
              {"window_id": 9, "confirm": True})
        check(lambda: client.window_close(9, confirm=False), "window_close",
              {"window_id": 9, "confirm": False})
        check(lambda: client.workspaces(), "workspaces", {})
        check(lambda: client.workspace_switch(2), "workspace_switch", {"index": 2})
        check(lambda: client.window_move_to_workspace(1, 2), "window_move_to_workspace",
              {"window_id": 1, "index": 2})
        check(lambda: client.clipboard_get(), "clipboard_get", {})
        check(lambda: client.clipboard_set("hello"), "clipboard_set", {"text": "hello"})
        check(lambda: client.wait_for_window("Save", class_name="Editor", timeout_ms=500),
              "wait_for_window",
              {"title": "Save", "class": "Editor", "timeout_ms": 500})
        check(lambda: client.wait_for_screen_change(region={"x": 0, "y": 0, "width": 10, "height": 10}),
              "wait_for_screen_change",
              {"region": {"x": 0, "y": 0, "width": 10, "height": 10}})
        check(lambda: client.launch_app("gedit", ["--new-window"]), "launch_app",
              {"command": "gedit", "args": ["--new-window"]})
        check(lambda: client.open_url("https://example.com"), "open_url",
              {"url": "https://example.com"})
        check(lambda: client.virtual_cursor(show=True, x=100, y=200), "virtual_cursor",
              {"show": True, "x": 100, "y": 200})
        check(lambda: client.virtual_cursor(show=False), "virtual_cursor",
              {"show": False})
        check(lambda: client.request_permission("Allow this?"), "request_permission",
              {"reason": "Allow this?"})
        check(lambda: client.status(), "status", {})
        check(lambda: client.session_status(), "session_status", {})

    def test_invalid_python_arguments(self) -> None:
        client = self.make_client()
        with self.assertRaises(ValueError):
            client.call("")
        with self.assertRaises(ValueError):
            client.call("mouse_move", x=1, y=2, id=5)
        with self.assertRaises(ValueError):
            client.call("window_info", id=5)
        with self.assertRaises(ValueError):
            client.call("screenshot", quality=object())
        # A rejected call must not leak a pending request.
        self.assertEqual(client.call("screen_info")["action"], "screen_info")
        with self.assertRaises(TypeError):
            client.call("screen_info", _timeout="soon")

    def test_timeout_and_late_response(self) -> None:
        client = self.make_client(request_timeout=0.15)
        with self.assertRaises(FossDiveError) as ctx:
            client.call("slow", seconds=0.5)
        self.assertEqual(ctx.exception.code, "TIMEOUT")
        self.assertEqual(ctx.exception.action, "slow")
        # The session still works after the late reply is discarded.
        response = client.call("screen_info", _timeout=3.0)
        self.assertEqual(response["action"], "screen_info")
        self.assertTrue(client.running)

    def test_crash_reports_stderr(self) -> None:
        client = self.make_client()
        with self.assertRaises(FossDiveError) as ctx:
            client.call("crash", message="fake exploded", exit_code=9)
        error = ctx.exception
        self.assertEqual(error.code, "PROCESS_EXITED")
        self.assertIn("exit code 9", error.message)
        self.assertIn("fake exploded", error.message)
        self.assertEqual(client.events, [])

    def test_unsolicited_event_does_not_break_matching(self) -> None:
        client = self.make_client()
        response = client.call("event")
        self.assertEqual(response["action"], "event")
        self.assertEqual(len(client.events), 1)
        self.assertEqual(client.events[0]["id"], None)
        self.assertEqual(client.events[0]["event"], "emergency_stop")
        self.assertEqual(client.call("screen_info")["action"], "screen_info")

    def test_thread_safe_calls(self) -> None:
        client = self.make_client(request_timeout=10.0)

        def worker(index):
            return client.call("screen_info", tag=index)

        with ThreadPoolExecutor(max_workers=8) as pool:
            results = list(pool.map(worker, range(16)))
        self.assertEqual({r["received"]["tag"] for r in results}, set(range(16)))
        self.assertEqual(len({r["id"] for r in results}), 16)
        self.assertTrue(all(r["action"] == "screen_info" for r in results))

    def test_context_manager_cleanup_and_restart(self) -> None:
        client = self.make_client()
        with client as desktop:
            first = desktop.call("screen_info")
            first_pid = first["pid"]
            self.assertEqual(client.pid, first_pid)
            self.assertTrue(client.running)
        self.assertFalse(client.started)
        self.assertFalse(client.running)
        log = self.log_records()
        self.assertEqual(log[-1]["action"], "shutdown")
        with client as desktop:
            second = desktop.call("screen_info")
            self.assertNotEqual(second["pid"], first_pid)
            self.assertEqual(second["action"], "screen_info")

    def test_graceful_close_is_idempotent(self) -> None:
        client = self.make_client()
        client.call("screen_info")
        client.close()
        self.assertFalse(client.started)
        client.close()
        actions = [record["action"] for record in self.log_records()]
        self.assertEqual(actions, ["screen_info", "shutdown"])

    def test_shutdown_method(self) -> None:
        client = self.make_client()
        first = client.call("screen_info")
        response = client.shutdown()
        self.assertEqual(response["action"], "shutdown")
        self.assertEqual(response["shutdown"], True)
        self.assertFalse(client.started)
        self.assertFalse(client.running)
        actions = [record["action"] for record in self.log_records()]
        self.assertEqual(actions, ["screen_info", "shutdown"])
        self.assertIsNotNone(first["pid"])
        # A stopped client can start a new session on demand.
        self.assertEqual(client.call("screen_info")["action"], "screen_info")

    def test_emergency_stop(self) -> None:
        client = self.make_client()
        client.call("screen_info")
        response = client.emergency_stop()
        self.assertEqual(response["action"], "emergency_stop")
        self.assertTrue(response["emergency_stop"])
        self.assertFalse(client.started)
        self.assertEqual(self.log_records()[-1]["action"], "emergency_stop")

    def test_protocol_error_line_is_recorded(self) -> None:
        client = self.make_client()
        self.assertEqual(client.protocol_errors, [])
        response = client.call("badline")
        self.assertEqual(response["success"], True)
        self.assertEqual(response["action"], "badline")
        errors = client.protocol_errors
        self.assertEqual(len(errors), 1)
        self.assertIn("invalid JSON", errors[0])
        self.assertEqual(client.call("screen_info")["success"], True)


def _safe_close(client: FossDive) -> None:
    try:
        client.close(graceful=False, timeout=1.0)
    except Exception:
        pass


if __name__ == "__main__":
    unittest.main()
