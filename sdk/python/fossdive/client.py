"""Thread-safe JSONL session client for FossDive.

The client starts ``fossdive --session`` and exchanges one JSON object per
line over stdin/stdout.  It uses only the Python standard library.
"""

from __future__ import annotations

import itertools
import json
import os
import shutil
import subprocess
import threading
from collections import deque
from typing import Any, Deque, Dict, Iterable, List, Mapping, Optional, Union

DEFAULT_REQUEST_TIMEOUT = 60.0


class FossDiveError(Exception):
    """An error returned by FossDive or raised while talking to it."""

    def __init__(
        self,
        code: str,
        message: str,
        *,
        action: Optional[str] = None,
        request_id: Any = None,
        response: Optional[Mapping[str, Any]] = None,
    ) -> None:
        self.code = str(code or "ERROR")
        self.message = str(message or "")
        self.action = action
        self.request_id = request_id
        self.response = dict(response) if response is not None else None
        text = f"{self.code}: {self.message}" if self.message else self.code
        super().__init__(text)


class _Pending:
    __slots__ = ("event", "response", "error", "action", "request_id")

    def __init__(self, action: str, request_id: Any) -> None:
        self.event = threading.Event()
        self.response: Optional[Dict[str, Any]] = None
        self.error: Optional[FossDiveError] = None
        self.action = action
        self.request_id = request_id


class FossDive:
    """Control FossDive through a JSONL session.

    Parameters
    ----------
    binary:
        Path to the ``fossdive`` executable.  When omitted, the
        ``FOSSDIVE_BIN`` environment variable is used, then ``fossdive`` on
        ``PATH``.
    args:
        Extra command-line options passed after ``--session`` (for example
        ``["--virtual-cursor"]``).
    env:
        Extra environment variables for the child process.  They are merged
        over the current environment.
    request_timeout:
        Default timeout in seconds for one request.  Use ``None`` to wait
        without a limit.
    """

    def __init__(
        self,
        binary: Optional[Union[str, "os.PathLike[str]"]] = None,
        *,
        args: Optional[Iterable[str]] = None,
        env: Optional[Mapping[str, str]] = None,
        request_timeout: Optional[float] = DEFAULT_REQUEST_TIMEOUT,
    ) -> None:
        if request_timeout is not None:
            if isinstance(request_timeout, bool) or not isinstance(
                request_timeout, (int, float)
            ):
                raise TypeError("request_timeout must be a number or None")
            if request_timeout < 0:
                raise ValueError("request_timeout cannot be negative")
            request_timeout = float(request_timeout)

        self._binary = os.fspath(binary) if binary is not None else None
        self._args = [str(arg) for arg in (args or [])]
        self._env_override = (
            {str(key): str(value) for key, value in env.items()} if env else {}
        )
        self._request_timeout = request_timeout

        self._proc: Optional[subprocess.Popen] = None
        self._started = False
        self._lock = threading.RLock()
        self._close_lock = threading.Lock()
        self._write_lock = threading.Lock()
        self._pending_lock = threading.Lock()
        self._pending_order: List[_Pending] = []
        self._events_lock = threading.Lock()
        self._events: Deque[Dict[str, Any]] = deque(maxlen=200)
        self._stderr_lock = threading.Lock()
        self._stderr_lines: Deque[str] = deque(maxlen=60)
        self._protocol_errors: Deque[str] = deque(maxlen=50)
        self._stdout_thread: Optional[threading.Thread] = None
        self._stderr_thread: Optional[threading.Thread] = None
        self._ids = itertools.count(1)

    # ------------------------------------------------------------------
    # Process lifecycle
    # ------------------------------------------------------------------
    def _child_env(self) -> Dict[str, str]:
        env = dict(os.environ)
        env.update(self._env_override)
        return env

    def _resolve_binary(self) -> str:
        candidate = self._binary
        if not candidate:
            candidate = self._env_override.get("FOSSDIVE_BIN")
        if not candidate:
            candidate = os.environ.get("FOSSDIVE_BIN")
        if not candidate:
            candidate = "fossdive"
        candidate = os.path.expanduser(candidate)

        has_separator = os.sep in candidate or (
            os.altsep is not None and os.altsep in candidate
        )
        if has_separator:
            resolved = (
                candidate
                if os.path.isfile(candidate) and os.access(candidate, os.X_OK)
                else None
            )
        else:
            resolved = shutil.which(candidate, path=self._child_env().get("PATH"))
        if resolved is None:
            raise FossDiveError(
                "BINARY_NOT_FOUND",
                "FossDive binary not found or not executable: {!r}. "
                "Pass binary=..., set FOSSDIVE_BIN, or install fossdive on PATH.".format(
                    candidate
                ),
            )
        return resolved

    def start(self) -> "FossDive":
        """Start the session process if it is not running."""
        with self._lock:
            if self._started:
                return self
            binary = self._resolve_binary()
            try:
                proc = subprocess.Popen(
                    [binary, "--session", *self._args],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    bufsize=-1,
                    env=self._child_env(),
                )
            except OSError as exc:
                raise FossDiveError(
                    "PROCESS_START_FAILED", "Cannot start FossDive: {}".format(exc)
                ) from exc

            with self._stderr_lock:
                self._stderr_lines.clear()
            with self._events_lock:
                self._events.clear()
            self._protocol_errors.clear()

            self._proc = proc
            self._started = True
            self._stdout_thread = threading.Thread(
                target=self._read_stdout,
                args=(proc,),
                name="fossdive-sdk-stdout",
                daemon=True,
            )
            self._stderr_thread = threading.Thread(
                target=self._read_stderr,
                args=(proc,),
                name="fossdive-sdk-stderr",
                daemon=True,
            )
            self._stderr_thread.start()
            self._stdout_thread.start()
            return self

    @property
    def started(self) -> bool:
        return self._started

    @property
    def running(self) -> bool:
        proc = self._proc
        return bool(self._started and proc is not None and proc.poll() is None)

    @property
    def pid(self) -> Optional[int]:
        proc = self._proc
        return proc.pid if proc is not None else None

    @property
    def events(self) -> List[Dict[str, Any]]:
        """Unsolicited session events (for example emergency_stop)."""
        with self._events_lock:
            return list(self._events)

    @property
    def protocol_errors(self) -> List[str]:
        """Unparseable or malformed stdout lines that were skipped."""
        return list(self._protocol_errors)

    def _stderr_tail(self, max_lines: int = 5) -> str:
        with self._stderr_lock:
            lines = list(self._stderr_lines)[-max_lines:]
        return " | ".join(lines)

    def _read_stderr(self, proc: subprocess.Popen) -> None:
        stream = proc.stderr
        if stream is None:
            return
        try:
            for raw in iter(stream.readline, b""):
                if not raw:
                    break
                text = raw.decode("utf-8", "replace").rstrip("\r\n")
                if text:
                    with self._stderr_lock:
                        self._stderr_lines.append(text)
        except (OSError, ValueError):
            pass

    def _read_stdout(self, proc: subprocess.Popen) -> None:
        stream = proc.stdout
        if stream is None:
            self._handle_eof(proc)
            return
        try:
            for raw in iter(stream.readline, b""):
                if not raw:
                    break
                text = raw.decode("utf-8", "replace").strip()
                if not text:
                    continue
                try:
                    message = json.loads(text)
                except (ValueError, json.JSONDecodeError) as exc:
                    self._protocol_errors.append(
                        "invalid JSON from FossDive: {} ({})".format(text[:200], exc)
                    )
                    continue
                if not isinstance(message, dict):
                    self._protocol_errors.append(
                        "non-object JSON from FossDive: {}".format(text[:200])
                    )
                    continue
                request_id = message.get("id")
                if request_id is None:
                    with self._events_lock:
                        self._events.append(message)
                    continue
                with self._pending_lock:
                    pending = None
                    for candidate in self._pending_order:
                        if (
                            candidate.request_id == request_id
                            and not candidate.event.is_set()
                        ):
                            pending = candidate
                            try:
                                self._pending_order.remove(candidate)
                            except ValueError:
                                pass
                            break
                if pending is None:
                    continue
                pending.response = message
                pending.event.set()
        except (OSError, ValueError):
            pass
        finally:
            self._handle_eof(proc)

    def _handle_eof(self, proc: subprocess.Popen) -> None:
        exit_code = proc.poll()
        if exit_code is None:
            try:
                exit_code = proc.wait(timeout=0.2)
            except Exception:
                exit_code = None
        err_thread = self._stderr_thread
        if err_thread is not None and err_thread is not threading.current_thread():
            err_thread.join(timeout=0.2)
        tail = self._stderr_tail()
        base = "FossDive session ended unexpectedly (exit code {}); no response was received.".format(
            exit_code
        )
        if tail:
            base += " stderr: " + tail
        with self._lock:
            current = self._proc is proc
        with self._pending_lock:
            items = list(self._pending_order)
            self._pending_order.clear()
        for pending in items:
            if pending.event.is_set():
                continue
            if current:
                pending.error = FossDiveError(
                    "PROCESS_EXITED",
                    base,
                    action=pending.action,
                    request_id=pending.request_id,
                )
            else:
                pending.error = FossDiveError(
                    "PROCESS_CLOSED",
                    "The FossDive session was closed before the response arrived.",
                    action=pending.action,
                    request_id=pending.request_id,
                )
            pending.event.set()

    def _fail_pending(self, code: str, message: str) -> None:
        with self._pending_lock:
            items = list(self._pending_order)
            self._pending_order.clear()
        for pending in items:
            if pending.event.is_set():
                continue
            pending.error = FossDiveError(
                code, message, action=pending.action, request_id=pending.request_id
            )
            pending.event.set()

    def _close_process(self, timeout: float = 5.0) -> None:
        with self._lock:
            proc = self._proc
            out_thread = self._stdout_thread
            err_thread = self._stderr_thread
        if proc is None:
            with self._lock:
                self._started = False
                self._proc = None
                self._stdout_thread = None
                self._stderr_thread = None
            return

        try:
            if proc.stdin is not None:
                proc.stdin.close()
        except (OSError, ValueError):
            pass
        if proc.poll() is None:
            try:
                proc.wait(timeout=max(0.05, timeout))
            except subprocess.TimeoutExpired:
                try:
                    proc.terminate()
                    proc.wait(timeout=1.0)
                except subprocess.TimeoutExpired:
                    try:
                        proc.kill()
                        proc.wait(timeout=1.0)
                    except subprocess.TimeoutExpired:
                        pass
                except OSError:
                    pass
        self._fail_pending(
            "PROCESS_CLOSED",
            "The FossDive session was closed before the response arrived.",
        )
        current = threading.current_thread()
        if out_thread is not None and out_thread is not current:
            out_thread.join(timeout=1.0)
        if err_thread is not None and err_thread is not current:
            err_thread.join(timeout=0.5)
        for stream in (proc.stdout, proc.stderr):
            try:
                if stream is not None:
                    stream.close()
            except (OSError, ValueError):
                pass
        with self._lock:
            self._proc = None
            self._started = False
            self._stdout_thread = None
            self._stderr_thread = None

    def close(self, graceful: bool = True, timeout: float = 5.0) -> None:
        """Stop the session process and release resources.

        When ``graceful`` is true and the process is running, the client first
        sends a ``shutdown`` request.  Cleanup errors are ignored.
        """
        with self._close_lock:
            if not self._started or self._proc is None:
                return
            if graceful and self._proc.poll() is None:
                try:
                    self.call("shutdown", _timeout=timeout)
                except Exception:
                    pass
            self._close_process(timeout=timeout)

    def __enter__(self) -> "FossDive":
        self.start()
        return self

    def __exit__(self, exc_type: Any, exc: Any, tb: Any) -> None:
        try:
            self.close()
        except Exception:
            pass

    def __del__(self) -> None:
        try:
            if getattr(self, "_started", False):
                self.close(graceful=False, timeout=0.2)
        except Exception:
            pass

    # ------------------------------------------------------------------
    # Core request method
    # ------------------------------------------------------------------
    def call(
        self, action: str, _timeout: Optional[float] = None, **params: Any
    ) -> Dict[str, Any]:
        """Send one JSONL request and return the full success response.

        ``None`` parameters are omitted.  Raise :class:`FossDiveError` on a
        failed response, a timeout, or an ended session.
        """
        if not isinstance(action, str) or not action:
            raise ValueError("action must be a non-empty string")
        if _timeout is not None:
            if isinstance(_timeout, bool) or not isinstance(_timeout, (int, float)):
                raise TypeError("_timeout must be a number or None")
            if _timeout < 0:
                raise ValueError("_timeout cannot be negative")

        request: Dict[str, Any] = {}
        for key, value in params.items():
            if value is None:
                continue
            if key == "action":
                raise ValueError("parameter name 'action' is reserved")
            if key == "id":
                raise ValueError(
                    "parameter name 'id' is reserved; use 'window_id' for window actions"
                )
            request[key] = value

        self.start()
        with self._lock:
            proc = self._proc
        if proc is None:
            raise FossDiveError("PROCESS_EXITED", "The FossDive session is not running.")

        request_id = next(self._ids)
        request["id"] = request_id
        request["action"] = action
        try:
            payload = (
                json.dumps(request, ensure_ascii=False, separators=(",", ":")) + "\n"
            ).encode("utf-8")
        except (TypeError, ValueError) as exc:
            raise ValueError("request parameters are not JSON serializable: {}".format(exc)) from exc

        pending = _Pending(action, request_id)
        with self._pending_lock:
            self._pending_order.append(pending)

        def discard_pending() -> None:
            with self._pending_lock:
                try:
                    self._pending_order.remove(pending)
                except ValueError:
                    pass

        if proc.poll() is not None:
            discard_pending()
            tail = self._stderr_tail()
            message = "FossDive process has already exited (exit code {}).".format(
                proc.poll()
            )
            if tail:
                message += " stderr: " + tail
            raise FossDiveError(
                "PROCESS_EXITED", message, action=action, request_id=request_id
            )

        try:
            with self._write_lock:
                if proc.stdin is None:
                    raise ValueError("session stdin is closed")
                proc.stdin.write(payload)
                proc.stdin.flush()
        except (BrokenPipeError, OSError, ValueError) as exc:
            discard_pending()
            tail = self._stderr_tail()
            message = "Cannot write to the FossDive session: {}".format(exc)
            if tail:
                message += " stderr: " + tail
            raise FossDiveError(
                "PROCESS_EXITED", message, action=action, request_id=request_id
            ) from exc

        effective_timeout = self._request_timeout if _timeout is None else float(_timeout)
        wait_seconds: Optional[float]
        if effective_timeout is None or effective_timeout <= 0:
            wait_seconds = None
        else:
            wait_seconds = effective_timeout
        finished = pending.event.wait(wait_seconds)
        if not finished and not pending.event.is_set():
            discard_pending()
            raise FossDiveError(
                "TIMEOUT",
                "No response for action {!r} within {} seconds.".format(
                    action, effective_timeout
                ),
                action=action,
                request_id=request_id,
            )

        if pending.error is not None:
            raise pending.error
        response = pending.response
        if response is None:
            raise FossDiveError(
                "NO_RESPONSE",
                "No response was received for action {!r}.".format(action),
                action=action,
                request_id=request_id,
            )
        if not response.get("success", False):
            error = response.get("error")
            if not isinstance(error, dict):
                error = {}
            code = error.get("code") or "ACTION_FAILED"
            message = error.get("message") or "FossDive reported a failed action."
            raise FossDiveError(
                str(code),
                str(message),
                action=str(response.get("action") or action),
                request_id=request_id,
                response=response,
            )
        return response

    # ------------------------------------------------------------------
    # Convenience methods
    # ------------------------------------------------------------------
    def status(self, **params: Any) -> Dict[str, Any]:
        return self.call("status", **params)

    def session_status(self, **params: Any) -> Dict[str, Any]:
        return self.call("session_status", **params)

    def screen_info(self, **params: Any) -> Dict[str, Any]:
        return self.call("screen_info", **params)

    def displays(self, **params: Any) -> Dict[str, Any]:
        return self.call("displays", **params)

    def screenshot(
        self, output: Optional[Union[str, "os.PathLike[str]"]] = None, **params: Any
    ) -> Dict[str, Any]:
        clean = {key: value for key, value in params.items() if value is not None}
        if output is not None:
            clean["output"] = os.fspath(output)
        return self.call("screenshot", **clean)

    def cursor_position(self, **params: Any) -> Dict[str, Any]:
        return self.call("cursor_position", **params)

    def mouse_move(self, x: int, y: int, **params: Any) -> Dict[str, Any]:
        return self.call("mouse_move", x=x, y=y, **params)

    def mouse_move_relative(self, dx: int, dy: int, **params: Any) -> Dict[str, Any]:
        return self.call("mouse_move_relative", dx=dx, dy=dy, **params)

    def click(
        self, button: str = "left", approval: Optional[str] = None, **params: Any
    ) -> Dict[str, Any]:
        return self.call("mouse_click", button=button, approval=approval, **params)

    def double_click(
        self, button: str = "left", approval: Optional[str] = None, **params: Any
    ) -> Dict[str, Any]:
        return self.call(
            "mouse_double_click", button=button, approval=approval, **params
        )

    def right_click(
        self, approval: Optional[str] = None, **params: Any
    ) -> Dict[str, Any]:
        return self.call("mouse_right_click", approval=approval, **params)

    def press_button(
        self, button: str = "left", approval: Optional[str] = None, **params: Any
    ) -> Dict[str, Any]:
        return self.call("mouse_press", button=button, approval=approval, **params)

    def release_button(self, button: str = "left", **params: Any) -> Dict[str, Any]:
        return self.call("mouse_release", button=button, **params)

    def scroll(
        self,
        direction: str,
        amount: int = 1,
        approval: Optional[str] = None,
        **params: Any,
    ) -> Dict[str, Any]:
        return self.call(
            "mouse_scroll",
            direction=direction,
            amount=amount,
            approval=approval,
            **params,
        )

    def drag(
        self,
        x1: int,
        y1: int,
        x2: int,
        y2: int,
        button: str = "left",
        duration_ms: Optional[int] = None,
        approval: Optional[str] = None,
        **params: Any,
    ) -> Dict[str, Any]:
        return self.call(
            "mouse_drag",
            x1=x1,
            y1=y1,
            x2=x2,
            y2=y2,
            button=button,
            duration_ms=duration_ms,
            approval=approval,
            **params,
        )

    def type_text(
        self, text: str, approval: Optional[str] = None, **params: Any
    ) -> Dict[str, Any]:
        return self.call("keyboard_type", text=text, approval=approval, **params)

    def key_press(
        self, key: str, approval: Optional[str] = None, **params: Any
    ) -> Dict[str, Any]:
        return self.call("keyboard_press", key=key, approval=approval, **params)

    def key_hold(
        self, key: str, approval: Optional[str] = None, **params: Any
    ) -> Dict[str, Any]:
        return self.call("keyboard_hold", key=key, approval=approval, **params)

    def key_release(self, key: str, **params: Any) -> Dict[str, Any]:
        return self.call("keyboard_release", key=key, **params)

    def hotkey(
        self, combo: str, approval: Optional[str] = None, **params: Any
    ) -> Dict[str, Any]:
        return self.call("keyboard_hotkey", combo=combo, approval=approval, **params)

    def windows(self, **params: Any) -> Dict[str, Any]:
        return self.call("windows", **params)

    def active_window(self, **params: Any) -> Dict[str, Any]:
        return self.call("active_window", **params)

    def window_info(self, window_id: Any, **params: Any) -> Dict[str, Any]:
        return self.call("window_info", window_id=window_id, **params)

    def window_focus(self, window_id: Any, **params: Any) -> Dict[str, Any]:
        return self.call("window_focus", window_id=window_id, **params)

    def window_move(
        self, window_id: Any, x: int, y: int, **params: Any
    ) -> Dict[str, Any]:
        return self.call("window_move", window_id=window_id, x=x, y=y, **params)

    def window_resize(
        self,
        window_id: Any,
        w: Optional[int] = None,
        h: Optional[int] = None,
        **params: Any,
    ) -> Dict[str, Any]:
        width = w if w is not None else params.pop("width", None)
        height = h if h is not None else params.pop("height", None)
        return self.call(
            "window_resize", window_id=window_id, width=width, height=height, **params
        )

    def window_minimize(self, window_id: Any, **params: Any) -> Dict[str, Any]:
        return self.call("window_minimize", window_id=window_id, **params)

    def window_maximize(self, window_id: Any, **params: Any) -> Dict[str, Any]:
        return self.call("window_maximize", window_id=window_id, **params)

    def window_restore(self, window_id: Any, **params: Any) -> Dict[str, Any]:
        return self.call("window_restore", window_id=window_id, **params)

    def window_fullscreen(
        self, window_id: Any, fullscreen: bool = True, **params: Any
    ) -> Dict[str, Any]:
        return self.call(
            "window_fullscreen", window_id=window_id, fullscreen=fullscreen, **params
        )

    def window_close(
        self, window_id: Any, confirm: bool = True, **params: Any
    ) -> Dict[str, Any]:
        return self.call("window_close", window_id=window_id, confirm=confirm, **params)

    def workspaces(self, **params: Any) -> Dict[str, Any]:
        return self.call("workspaces", **params)

    def workspace_switch(self, index: int, **params: Any) -> Dict[str, Any]:
        return self.call("workspace_switch", index=index, **params)

    def window_move_to_workspace(
        self, window_id: Any, index: int, **params: Any
    ) -> Dict[str, Any]:
        return self.call(
            "window_move_to_workspace", window_id=window_id, index=index, **params
        )

    def clipboard_get(self, **params: Any) -> Dict[str, Any]:
        return self.call("clipboard_get", **params)

    def clipboard_set(self, text: str, **params: Any) -> Dict[str, Any]:
        return self.call("clipboard_set", text=text, **params)

    def wait_for_window(
        self,
        title: Optional[str] = None,
        class_name: Optional[str] = None,
        timeout_ms: Optional[int] = None,
        interval_ms: Optional[int] = None,
        **params: Any,
    ) -> Dict[str, Any]:
        return self.call(
            "wait_for_window",
            title=title,
            **{"class": class_name},
            timeout_ms=timeout_ms,
            interval_ms=interval_ms,
            **params,
        )

    def wait_for_screen_change(
        self,
        region: Optional[Mapping[str, int]] = None,
        timeout_ms: Optional[int] = None,
        interval_ms: Optional[int] = None,
        **params: Any,
    ) -> Dict[str, Any]:
        return self.call(
            "wait_for_screen_change",
            region=region,
            timeout_ms=timeout_ms,
            interval_ms=interval_ms,
            **params,
        )

    def launch_app(
        self,
        command: str,
        args: Optional[Iterable[str]] = None,
        **params: Any,
    ) -> Dict[str, Any]:
        clean_args = list(args) if args is not None else None
        return self.call("launch_app", command=command, args=clean_args, **params)

    def open_url(self, url: str, **params: Any) -> Dict[str, Any]:
        return self.call("open_url", url=url, **params)
    def virtual_cursor(
        self,
        show: Optional[bool] = None,
        x: Optional[int] = None,
        y: Optional[int] = None,
        **params: Any,
    ) -> Dict[str, Any]:
        return self.call("virtual_cursor", show=show, x=x, y=y, **params)

    def request_permission(self, reason: str, **params: Any) -> Dict[str, Any]:
        return self.call("request_permission", reason=reason, **params)

    def emergency_stop(self, **params: Any) -> Dict[str, Any]:
        try:
            response = self.call("emergency_stop", **params)
        except Exception:
            self._close_process(timeout=1.0)
            raise
        self._close_process(timeout=5.0)
        return response

    def shutdown(self, **params: Any) -> Dict[str, Any]:
        """Ask the session to exit, wait for the process, and stop the client."""
        try:
            response = self.call("shutdown", **params)
        except Exception:
            self._close_process(timeout=1.0)
            raise
        self._close_process(timeout=5.0)
        return response
