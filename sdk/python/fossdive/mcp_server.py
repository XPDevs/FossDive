"""Model Context Protocol (MCP) stdio server for FossDive.

The server speaks JSON-RPC 2.0 with newline-delimited JSON on stdin/stdout and
starts one ``fossdive --session`` process lazily on the first tool call.
"""

from __future__ import annotations

import argparse
import json
import sys
import threading
from typing import Any, Dict, List, Optional, TextIO, Tuple

from .client import DEFAULT_REQUEST_TIMEOUT, FossDive, FossDiveError

SUPPORTED_PROTOCOL_VERSIONS = ("2025-06-18", "2025-03-26", "2024-11-05")
SERVER_NAME = "fossdive"
SERVER_VERSION = "1.0.0"


def _schema(
    properties: Optional[Dict[str, Any]] = None,
    required: Optional[List[str]] = None,
    *,
    additional_properties: bool = False,
) -> Dict[str, Any]:
    schema: Dict[str, Any] = {
        "type": "object",
        "properties": properties or {},
        "additionalProperties": additional_properties,
    }
    if required:
        schema["required"] = list(required)
    return schema


TOOLS: List[Dict[str, Any]] = [
    {
        "name": "fossdive_status",
        "description": "Report the active FossDive backend, capabilities, permissions and displays.",
        "inputSchema": _schema(),
    },
    {
        "name": "fossdive_screenshot",
        "description": "Capture the desktop, one display, a window id, or a screen region to a PNG/JPEG file.",
        "inputSchema": _schema(
            {
                "output": {"type": "string", "description": "Output file path."},
                "image_format": {"type": "string", "enum": ["png", "jpeg"]},
                "quality": {"type": "integer", "minimum": 1, "maximum": 100},
                "compression": {"type": "integer", "minimum": 0, "maximum": 9},
                "display": {"type": "integer"},
                "window": {
                    "type": ["string", "integer"],
                    "description": "Window id (hex string or integer).",
                },
                "region": {
                    "type": "object",
                    "properties": {
                        "x": {"type": "integer"},
                        "y": {"type": "integer"},
                        "width": {"type": "integer"},
                        "height": {"type": "integer"},
                    },
                    "required": ["x", "y", "width", "height"],
                },
                "max_width": {"type": "integer", "minimum": 1},
                "max_height": {"type": "integer", "minimum": 1},
                "skip_if_unchanged": {"type": "boolean"},
            }
        ),
    },
    {
        "name": "fossdive_click",
        "description": "Click at the current pointer position. Set double=true for a double-click.",
        "inputSchema": _schema(
            {
                "button": {"type": "string", "enum": ["left", "middle", "right"]},
                "double": {"type": "boolean"},
                "approval": {
                    "type": "string",
                    "description": "Text shown to the user in an Allow/Deny prompt first.",
                },
            }
        ),
    },
    {
        "name": "fossdive_move",
        "description": "Move the pointer to absolute virtual-desktop coordinates.",
        "inputSchema": _schema(
            {"x": {"type": "integer"}, "y": {"type": "integer"}},
            ["x", "y"],
        ),
    },
    {
        "name": "fossdive_type",
        "description": "Type UTF-8 text into the focused window.",
        "inputSchema": _schema(
            {
                "text": {"type": "string"},
                "approval": {"type": "string"},
            },
            ["text"],
        ),
    },
    {
        "name": "fossdive_key",
        "description": "Tap one key (key) or press a hotkey combination (combo, for example CTRL+L).",
        "inputSchema": _schema(
            {
                "key": {"type": "string"},
                "combo": {"type": "string"},
                "approval": {"type": "string"},
            }
        ),
    },
    {
        "name": "fossdive_scroll",
        "description": "Scroll the mouse wheel up, down, left or right.",
        "inputSchema": _schema(
            {
                "direction": {
                    "type": "string",
                    "enum": ["up", "down", "left", "right"],
                },
                "amount": {"type": "integer", "minimum": 1, "maximum": 100},
                "approval": {"type": "string"},
            },
            ["direction"],
        ),
    },
    {
        "name": "fossdive_windows",
        "description": "List open windows, or return the active window when active=true.",
        "inputSchema": _schema({"active": {"type": "boolean"}}),
    },
    {
        "name": "fossdive_request_permission",
        "description": "Show an Allow/Deny prompt to the user and return their answer.",
        "inputSchema": _schema(
            {"reason": {"type": "string"}}, ["reason"]
        ),
    },
    {
        "name": "fossdive_action",
        "description": (
            "Call any FossDive session action directly. Use this for actions "
            "that do not have a dedicated tool."
        ),
        "inputSchema": _schema(
            {
                "action": {
                    "type": "string",
                    "description": "Protocol action name, for example mouse_drag.",
                },
                "arguments": {
                    "type": "object",
                    "description": "Action parameters as a JSON object.",
                    "additionalProperties": True,
                },
            },
            ["action"],
            additional_properties=False,
        ),
    },
]


def _tool_result(result: Any) -> Dict[str, Any]:
    text = json.dumps(result, ensure_ascii=False, separators=(",", ":"))
    return {
        "content": [{"type": "text", "text": text}],
        "isError": False,
    }


def _tool_error(code: str, message: str) -> Dict[str, Any]:
    payload = {"error": {"code": code, "message": message}}
    text = json.dumps(payload, ensure_ascii=False, separators=(",", ":"))
    return {
        "content": [{"type": "text", "text": text}],
        "isError": True,
    }


def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def _require_dict(value: Any) -> Dict[str, Any]:
    if value is None:
        return {}
    if not isinstance(value, dict):
        raise ValueError("tool arguments must be a JSON object")
    return value


def _check_allowed(args: Dict[str, Any], allowed: Tuple[str, ...]) -> None:
    unknown = sorted(set(args) - set(allowed))
    if unknown:
        raise ValueError("unknown argument(s): {}".format(", ".join(unknown)))


def _opt_str(args: Dict[str, Any], key: str) -> Optional[str]:
    value = args.get(key)
    if value is None:
        return None
    if not isinstance(value, str):
        raise ValueError("argument {!r} must be a string".format(key))
    return value


def _req_str(args: Dict[str, Any], key: str) -> str:
    if key not in args:
        raise ValueError("missing required argument: {}".format(key))
    value = args[key]
    if not isinstance(value, str) or value == "":
        raise ValueError("argument {!r} must be a non-empty string".format(key))
    return value


def _opt_int(args: Dict[str, Any], key: str) -> Optional[int]:
    value = args.get(key)
    if value is None:
        return None
    if not _is_int(value):
        raise ValueError("argument {!r} must be an integer".format(key))
    return value


def _req_int(args: Dict[str, Any], key: str) -> int:
    if key not in args:
        raise ValueError("missing required argument: {}".format(key))
    value = _opt_int(args, key)
    if value is None:
        raise ValueError("argument {!r} must be an integer".format(key))
    return value


def _opt_bool(args: Dict[str, Any], key: str) -> Optional[bool]:
    value = args.get(key)
    if value is None:
        return None
    if not isinstance(value, bool):
        raise ValueError("argument {!r} must be a boolean".format(key))
    return value


class FossDiveMCPServer:
    """Newline-delimited MCP JSON-RPC server backed by one FossDive session."""

    def __init__(
        self,
        binary: Optional[str] = None,
        *,
        request_timeout: Optional[float] = DEFAULT_REQUEST_TIMEOUT,
        client: Optional[FossDive] = None,
    ) -> None:
        self._client = client or FossDive(
            binary=binary, request_timeout=request_timeout
        )
        self._closed = False
        self._close_lock = threading.Lock()

    # ------------------------------------------------------------------
    # Helpers
    # ------------------------------------------------------------------
    @staticmethod
    def _error_response(
        request_id: Any, code: int, message: str, data: Any = None
    ) -> Dict[str, Any]:
        error: Dict[str, Any] = {"code": code, "message": message}
        if data is not None:
            error["data"] = data
        return {"jsonrpc": "2.0", "id": request_id, "error": error}

    @staticmethod
    def _result_response(request_id: Any, result: Any) -> Dict[str, Any]:
        return {"jsonrpc": "2.0", "id": request_id, "result": result}

    def close(self) -> None:
        with self._close_lock:
            if self._closed:
                return
            self._closed = True
            try:
                self._client.close()
            except Exception:
                pass

    def tool_names(self) -> List[str]:
        return [tool["name"] for tool in TOOLS]

    # ------------------------------------------------------------------
    # Tool dispatch
    # ------------------------------------------------------------------
    def _dispatch_tool(self, name: str, arguments: Any) -> Dict[str, Any]:
        if name not in self.tool_names():
            return _tool_error("UNKNOWN_TOOL", "Unknown tool: {}".format(name))
        try:
            args = _require_dict(arguments)
            return _tool_result(self._run_tool(name, args))
        except FossDiveError as exc:
            return _tool_error(exc.code, exc.message)
        except ValueError as exc:
            return _tool_error("INVALID_ARGUMENTS", str(exc))
        except Exception as exc:  # Keep the MCP server alive on tool failures.
            return _tool_error("INTERNAL_ERROR", "{}: {}".format(type(exc).__name__, exc))

    def _run_tool(self, name: str, args: Dict[str, Any]) -> Dict[str, Any]:
        if name == "fossdive_status":
            _check_allowed(args, ())
            return self._client.status()

        if name == "fossdive_screenshot":
            allowed = (
                "output",
                "image_format",
                "quality",
                "compression",
                "display",
                "window",
                "region",
                "max_width",
                "max_height",
                "skip_if_unchanged",
            )
            _check_allowed(args, allowed)
            clean = {key: value for key, value in args.items() if value is not None}
            return self._client.call("screenshot", **clean)

        if name == "fossdive_click":
            _check_allowed(args, ("button", "double", "approval"))
            button = _opt_str(args, "button") or "left"
            if button not in ("left", "middle", "right"):
                raise ValueError("button must be left, middle or right")
            double = _opt_bool(args, "double")
            approval = _opt_str(args, "approval")
            if double:
                return self._client.double_click(button=button, approval=approval)
            return self._client.click(button=button, approval=approval)

        if name == "fossdive_move":
            _check_allowed(args, ("x", "y"))
            return self._client.mouse_move(_req_int(args, "x"), _req_int(args, "y"))

        if name == "fossdive_type":
            _check_allowed(args, ("text", "approval"))
            if "text" not in args or not isinstance(args["text"], str):
                raise ValueError("argument 'text' must be a string")
            return self._client.type_text(
                args["text"], approval=_opt_str(args, "approval")
            )

        if name == "fossdive_key":
            _check_allowed(args, ("key", "combo", "approval"))
            key = _opt_str(args, "key")
            combo = _opt_str(args, "combo")
            approval = _opt_str(args, "approval")
            if bool(key) == bool(combo):
                raise ValueError("provide exactly one of 'key' or 'combo'")
            if combo:
                return self._client.hotkey(combo, approval=approval)
            return self._client.key_press(key or "", approval=approval)

        if name == "fossdive_scroll":
            _check_allowed(args, ("direction", "amount", "approval"))
            direction = _req_str(args, "direction")
            if direction not in ("up", "down", "left", "right"):
                raise ValueError("direction must be up, down, left or right")
            amount = _opt_int(args, "amount")
            return self._client.scroll(
                direction,
                amount=1 if amount is None else amount,
                approval=_opt_str(args, "approval"),
            )

        if name == "fossdive_windows":
            _check_allowed(args, ("active",))
            if _opt_bool(args, "active"):
                return self._client.active_window()
            return self._client.windows()

        if name == "fossdive_request_permission":
            _check_allowed(args, ("reason",))
            return self._client.request_permission(_req_str(args, "reason"))

        if name == "fossdive_action":
            _check_allowed(args, ("action", "arguments"))
            action = _req_str(args, "action")
            action_args = args.get("arguments")
            if action_args is None:
                action_args = {}
            if not isinstance(action_args, dict):
                raise ValueError("argument 'arguments' must be a JSON object")
            if "action" in action_args:
                raise ValueError("'action' cannot be inside arguments")
            return self._client.call(action, **action_args)

        raise ValueError("unknown tool: {}".format(name))

    # ------------------------------------------------------------------
    # JSON-RPC handling
    # ------------------------------------------------------------------
    def _initialize_result(self, params: Dict[str, Any]) -> Dict[str, Any]:
        requested = params.get("protocolVersion")
        version = (
            requested
            if isinstance(requested, str) and requested in SUPPORTED_PROTOCOL_VERSIONS
            else SUPPORTED_PROTOCOL_VERSIONS[0]
        )
        return {
            "protocolVersion": version,
            "capabilities": {"tools": {"listChanged": False}},
            "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
            "instructions": (
                "FossDive controls a desktop. Take a screenshot first, then use "
                "the input tools. Pass approval text when an action needs the "
                "user's consent. The session starts on the first tool call."
            ),
        }

    def handle_request(self, method: str, params: Any, request_id: Any) -> Dict[str, Any]:
        if method == "initialize":
            if params is None:
                params = {}
            if not isinstance(params, dict):
                return self._error_response(
                    request_id, -32602, "initialize params must be an object"
                )
            return self._result_response(request_id, self._initialize_result(params))

        if method == "ping":
            return self._result_response(request_id, {})

        if method == "tools/list":
            if params is not None and not isinstance(params, dict):
                return self._error_response(
                    request_id, -32602, "tools/list params must be an object"
                )
            return self._result_response(request_id, {"tools": TOOLS})

        if method == "tools/call":
            if not isinstance(params, dict):
                return self._error_response(
                    request_id, -32602, "tools/call params must be an object"
                )
            name = params.get("name")
            if not isinstance(name, str) or not name:
                return self._error_response(
                    request_id, -32602, "tools/call requires a string 'name'"
                )
            if "arguments" in params and params["arguments"] is not None and not isinstance(
                params["arguments"], dict
            ):
                return self._result_response(
                    request_id,
                    _tool_error("INVALID_ARGUMENTS", "arguments must be a JSON object"),
                )
            result = self._dispatch_tool(name, params.get("arguments"))
            return self._result_response(request_id, result)

        if method == "shutdown":
            self.close()
            return self._result_response(request_id, {})

        return self._error_response(request_id, -32601, "Method not found: {}".format(method))

    def handle_message(self, message: Any) -> Optional[Dict[str, Any]]:
        """Handle one decoded JSON-RPC message. Return a response or None."""
        if not isinstance(message, dict):
            return self._error_response(None, -32600, "Invalid Request")
        has_id = "id" in message
        request_id = message.get("id")
        method = message.get("method")
        if not isinstance(method, str) or not method:
            if not has_id:
                return None
            return self._error_response(request_id, -32600, "Invalid Request")
        params = message.get("params")
        if not has_id:
            # Notifications such as notifications/initialized need no reply.
            if method == "exit":
                self.close()
            return None
        return self.handle_request(method, params, request_id)

    @staticmethod
    def _write_json(stream: TextIO, payload: Any) -> None:
        stream.write(json.dumps(payload, ensure_ascii=False, separators=(",", ":")))
        stream.write("\n")
        stream.flush()

    def serve(self, stdin: Optional[TextIO] = None, stdout: Optional[TextIO] = None) -> int:
        in_stream = stdin if stdin is not None else sys.stdin
        out_stream = stdout if stdout is not None else sys.stdout
        try:
            for raw_line in in_stream:
                line = raw_line.strip()
                if not line:
                    continue
                try:
                    message = json.loads(line)
                except (ValueError, json.JSONDecodeError) as exc:
                    self._write_json(
                        out_stream,
                        self._error_response(
                            None, -32700, "Parse error: {}".format(exc)
                        ),
                    )
                    continue
                if isinstance(message, list):
                    responses = []
                    if not message:
                        responses.append(
                            self._error_response(None, -32600, "Invalid Request")
                        )
                    else:
                        for item in message:
                            response = self.handle_message(item)
                            if response is not None:
                                responses.append(response)
                    if responses:
                        self._write_json(out_stream, responses)
                    continue
                response = self.handle_message(message)
                if response is not None:
                    self._write_json(out_stream, response)
        except BrokenPipeError:
            pass
        finally:
            self.close()
        return 0


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        prog="fossdive-mcp",
        description="Run the FossDive Model Context Protocol stdio server.",
    )
    parser.add_argument(
        "--binary",
        default=None,
        help="Path to the fossdive executable (default: FOSSDIVE_BIN or PATH).",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_REQUEST_TIMEOUT,
        help="Default request timeout in seconds (0 waits without a limit).",
    )
    args = parser.parse_args(argv)
    for stream in (sys.stdin, sys.stdout):
        reconfigure = getattr(stream, "reconfigure", None)
        if callable(reconfigure):
            try:
                reconfigure(encoding="utf-8")
            except (ValueError, OSError):
                pass
    server = FossDiveMCPServer(binary=args.binary, request_timeout=args.timeout)
    try:
        return server.serve()
    except KeyboardInterrupt:
        server.close()
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
