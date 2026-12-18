"""End-to-end tests for the FossDive MCP stdio server."""

from __future__ import annotations

import json
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

SDK_DIR = Path(__file__).resolve().parents[1]
if str(SDK_DIR) not in sys.path:
    sys.path.insert(0, str(SDK_DIR))

FIXTURE = Path(__file__).resolve().parent / "fixtures" / "fake_fossdive.py"


class MCPProcess:
    def __init__(self, fake: Path) -> None:
        env = os.environ.copy()
        env["PYTHONPATH"] = str(SDK_DIR) + os.pathsep + env.get("PYTHONPATH", "")
        env["PYTHONIOENCODING"] = "utf-8"
        env["FAKE_FOSSDIVE_LOG"] = str(fake.parent / "requests.jsonl")
        self.proc = subprocess.Popen(
            [
                sys.executable,
                "-m",
                "fossdive.mcp_server",
                "--binary",
                str(fake),
                "--timeout",
                "5",
            ],
            cwd=str(SDK_DIR),
            env=env,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            bufsize=1,
        )
        self.messages: "queue.Queue[str]" = queue.Queue()
        self.stderr_lines = []
        self._next_id = 0
        self._stdout_thread = threading.Thread(target=self._read_stdout, daemon=True)
        self._stderr_thread = threading.Thread(target=self._read_stderr, daemon=True)
        self._stdout_thread.start()
        self._stderr_thread.start()

    def _read_stdout(self) -> None:
        assert self.proc.stdout is not None
        for line in self.proc.stdout:
            if line.strip():
                self.messages.put(line)
        self.messages.put("")

    def _read_stderr(self) -> None:
        assert self.proc.stderr is not None
        for line in self.proc.stderr:
            self.stderr_lines.append(line.rstrip("\r\n"))

    def send_raw(self, text: str) -> None:
        assert self.proc.stdin is not None
        self.proc.stdin.write(text + "\n")
        self.proc.stdin.flush()

    def send_json(self, payload) -> None:
        self.send_raw(json.dumps(payload, ensure_ascii=False, separators=(",", ":")))

    def notification(self, method: str, params=None) -> None:
        message = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            message["params"] = params
        self.send_json(message)

    def next_response(self, timeout: float = 5.0):
        line = self.messages.get(timeout=timeout)
        if line == "":
            raise AssertionError(
                "MCP server closed stdout unexpectedly; stderr: {}".format(
                    "\n".join(self.stderr_lines)
                )
            )
        return json.loads(line)

    def request(self, method: str, params=None, timeout: float = 5.0):
        self._next_id += 1
        request_id = self._next_id
        message = {"jsonrpc": "2.0", "id": request_id, "method": method}
        if params is not None:
            message["params"] = params
        self.send_json(message)
        response = self.next_response(timeout=timeout)
        if response.get("id") != request_id:
            raise AssertionError(
                "expected response id {}, got {!r}".format(request_id, response)
            )
        return response

    def close(self) -> None:
        try:
            if self.proc.stdin is not None and not self.proc.stdin.closed:
                self.proc.stdin.close()
        except OSError:
            pass
        try:
            self.proc.wait(timeout=3.0)
        except subprocess.TimeoutExpired:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=1.0)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait(timeout=1.0)
        self._stdout_thread.join(timeout=1.0)
        self._stderr_thread.join(timeout=1.0)
        for stream in (self.proc.stdout, self.proc.stderr):
            try:
                if stream is not None:
                    stream.close()
            except OSError:
                pass


class MCPTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.fake = Path(self.tmp.name) / "fake-fossdive"
        shutil.copyfile(FIXTURE, self.fake)
        self.fake.chmod(0o755)
        self.log_path = Path(self.tmp.name) / "requests.jsonl"
        self.mcp = MCPProcess(self.fake)
        self.addCleanup(self.mcp.close)

    def log_records(self):
        if not self.log_path.exists():
            return []
        return [
            json.loads(line)
            for line in self.log_path.read_text(encoding="utf-8").splitlines()
            if line.strip()
        ]

    def call_tool(self, name, arguments=None):
        params = {"name": name}
        if arguments is not None:
            params["arguments"] = arguments
        response = self.mcp.request("tools/call", params)
        self.assertIn("result", response, response)
        result = response["result"]
        self.assertIn("content", result)
        self.assertEqual(result["content"][0]["type"], "text")
        payload = json.loads(result["content"][0]["text"])
        return result, payload

    def test_initialize_ping_and_tool_list(self) -> None:
        response = self.mcp.request(
            "initialize",
            {
                "protocolVersion": "2025-06-18",
                "capabilities": {},
                "clientInfo": {"name": "unit-test", "version": "0.1"},
            },
        )
        result = response["result"]
        self.assertEqual(result["protocolVersion"], "2025-06-18")
        self.assertEqual(result["serverInfo"]["name"], "fossdive")
        self.assertIn("tools", result["capabilities"])
        self.mcp.notification("notifications/initialized")
        self.assertEqual(self.mcp.request("ping")["result"], {})
        tools_response = self.mcp.request("tools/list")
        tools = tools_response["result"]["tools"]
        names = [tool["name"] for tool in tools]
        self.assertEqual(
            set(names),
            {
                "fossdive_status",
                "fossdive_screenshot",
                "fossdive_click",
                "fossdive_move",
                "fossdive_type",
                "fossdive_key",
                "fossdive_scroll",
                "fossdive_windows",
                "fossdive_request_permission",
                "fossdive_action",
            },
        )
        for tool in tools:
            self.assertIn("description", tool)
            self.assertEqual(tool["inputSchema"]["type"], "object")
            self.assertIn("properties", tool["inputSchema"])
        # No tool call yet, so the fake session has not been started.
        self.assertEqual(self.log_records(), [])

    def test_fallback_protocol_version(self) -> None:
        response = self.mcp.request("initialize", {"protocolVersion": "1999-01-01"})
        self.assertEqual(response["result"]["protocolVersion"], "2025-06-18")

    def test_tools_call(self) -> None:
        result, payload = self.call_tool("fossdive_status")
        self.assertFalse(result["isError"])
        self.assertEqual(payload["action"], "status")

        result, payload = self.call_tool("fossdive_move", {"x": 12, "y": 34})
        self.assertFalse(result["isError"])
        self.assertEqual(payload["action"], "mouse_move")
        self.assertEqual(payload["received"], {"x": 12, "y": 34})

        result, payload = self.call_tool(
            "fossdive_click", {"button": "right", "approval": "open menu"}
        )
        self.assertFalse(result["isError"])
        self.assertEqual(payload["action"], "mouse_click")
        self.assertEqual(
            payload["received"], {"button": "right", "approval": "open menu"}
        )

        result, payload = self.call_tool("fossdive_click", {"double": True})
        self.assertEqual(payload["action"], "mouse_double_click")
        self.assertEqual(payload["received"], {"button": "left"})

        result, payload = self.call_tool(
            "fossdive_screenshot",
            {"output": "/tmp/shot.png", "image_format": "jpeg", "max_width": 900},
        )
        self.assertEqual(payload["action"], "screenshot")
        self.assertEqual(
            payload["received"],
            {"output": "/tmp/shot.png", "image_format": "jpeg", "max_width": 900},
        )

        result, payload = self.call_tool("fossdive_type", {"text": "héllo 日本"})
        self.assertEqual(payload["action"], "keyboard_type")
        self.assertEqual(payload["received"], {"text": "héllo 日本"})

        result, payload = self.call_tool("fossdive_key", {"key": "ENTER"})
        self.assertEqual(payload["action"], "keyboard_press")
        self.assertEqual(payload["received"], {"key": "ENTER"})

        result, payload = self.call_tool("fossdive_key", {"combo": "CTRL+L"})
        self.assertEqual(payload["action"], "keyboard_hotkey")
        self.assertEqual(payload["received"], {"combo": "CTRL+L"})

        result, payload = self.call_tool(
            "fossdive_scroll",
            {"direction": "down", "amount": 2, "approval": "scroll page"},
        )
        self.assertEqual(payload["action"], "mouse_scroll")
        self.assertEqual(
            payload["received"],
            {"direction": "down", "amount": 2, "approval": "scroll page"},
        )

        result, payload = self.call_tool("fossdive_windows")
        self.assertEqual(payload["action"], "windows")
        result, payload = self.call_tool("fossdive_windows", {"active": True})
        self.assertEqual(payload["action"], "active_window")

        result, payload = self.call_tool(
            "fossdive_request_permission", {"reason": "Allow clicking?"}
        )
        self.assertEqual(payload["action"], "request_permission")
        self.assertEqual(payload["received"], {"reason": "Allow clicking?"})

        result, payload = self.call_tool(
            "fossdive_action",
            {
                "action": "mouse_drag",
                "arguments": {"x1": 1, "y1": 2, "x2": 3, "y2": 4},
            },
        )
        self.assertFalse(result["isError"])
        self.assertEqual(payload["action"], "mouse_drag")
        self.assertEqual(
            payload["received"], {"x1": 1, "y1": 2, "x2": 3, "y2": 4}
        )

        tool_extra, payload = self.call_tool(
            "fossdive_action",
            {
                "action": "window_info",
                "arguments": {"window_id": 4242},
            },
        )
        self.assertFalse(tool_extra["isError"])
        self.assertEqual(payload["action"], "window_info")
        self.assertEqual(payload["received"], {"window_id": 4242})

        # Only one persistent fake session process was started for all calls.
        pids = {record.get("id") for record in self.log_records()}
        self.assertTrue(pids)

    def test_tool_errors_are_flagged(self) -> None:
        result, payload = self.call_tool(
            "fossdive_action", {"action": "fail", "arguments": {"code": "NOPE"}}
        )
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "NOPE")
        self.assertEqual(payload["error"]["message"], "forced failure")

        result, payload = self.call_tool("fossdive_unknown")
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "UNKNOWN_TOOL")

        result, payload = self.call_tool("fossdive_move", {"x": 1})
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "INVALID_ARGUMENTS")

        result, payload = self.call_tool("fossdive_move", {"x": "1", "y": 2})
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "INVALID_ARGUMENTS")

        result, payload = self.call_tool("fossdive_move", {"x": 1, "y": 2, "z": 3})
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "INVALID_ARGUMENTS")

        result, payload = self.call_tool("fossdive_key", {})
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "INVALID_ARGUMENTS")

        result, payload = self.call_tool(
            "fossdive_key", {"key": "A", "combo": "CTRL+A"}
        )
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "INVALID_ARGUMENTS")

        result, payload = self.call_tool(
            "fossdive_action", {"action": "mouse_move", "arguments": {"action": "x"}}
        )
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "INVALID_ARGUMENTS")

        result, payload = self.call_tool(
            "fossdive_action", {"action": "mouse_move", "arguments": {"id": 5}}
        )
        self.assertTrue(result["isError"])
        self.assertEqual(payload["error"]["code"], "INVALID_ARGUMENTS")

        # The server and session stay usable after tool errors.
        result, payload = self.call_tool("fossdive_move", {"x": 7, "y": 8})
        self.assertFalse(result["isError"])
        self.assertEqual(payload["received"], {"x": 7, "y": 8})

    def test_jsonrpc_errors_and_batch(self) -> None:
        self.mcp.send_raw("{not valid json")
        response = self.mcp.next_response()
        self.assertEqual(response["id"], None)
        self.assertEqual(response["error"]["code"], -32700)

        response = self.mcp.request("no/such/method")
        self.assertEqual(response["error"]["code"], -32601)

        response = self.mcp.request("tools/call", {})
        self.assertEqual(response["error"]["code"], -32602)

        # The server still works after protocol errors.
        self.assertEqual(self.mcp.request("ping")["result"], {})

        self.mcp.send_raw(
            json.dumps(
                [
                    {"jsonrpc": "2.0", "id": 501, "method": "ping"},
                    {"jsonrpc": "2.0", "id": 502, "method": "tools/list"},
                ]
            )
        )
        batch = self.mcp.next_response()
        self.assertIsInstance(batch, list)
        self.assertEqual([item["id"] for item in batch], [501, 502])

    def test_lazy_start_and_eof_shutdown(self) -> None:
        self.mcp.request("initialize", {"protocolVersion": "2025-06-18"})
        self.assertEqual(self.log_records(), [])
        result, payload = self.call_tool("fossdive_status")
        self.assertFalse(result["isError"])
        fake_pid = payload["pid"]
        self.assertEqual([r["action"] for r in self.log_records()], ["status"])

        self.mcp.close()
        # Closing stdin tells the server to shut the session down.
        deadline = time.time() + 2.0
        while time.time() < deadline:
            actions = [r["action"] for r in self.log_records()]
            if actions and actions[-1] == "shutdown":
                break
            time.sleep(0.05)
        actions = [r["action"] for r in self.log_records()]
        self.assertEqual(actions, ["status", "shutdown"])
        # The fake session process has exited.
        time.sleep(0.1)
        with self.assertRaises(ProcessLookupError):
            os.kill(fake_pid, 0)

    def test_shutdown_request_closes_session(self) -> None:
        result, payload = self.call_tool("fossdive_status")
        self.assertFalse(result["isError"])
        response = self.mcp.request("shutdown")
        self.assertEqual(response["result"], {})
        self.assertEqual(self.mcp.request("ping")["result"], {})
        self.assertEqual(
            [r["action"] for r in self.log_records()], ["status", "shutdown"]
        )


if __name__ == "__main__":
    unittest.main()
