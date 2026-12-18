#!/usr/bin/env python3
"""Fake FossDive session used by the SDK unit tests.

It speaks the same newline-delimited JSON protocol as ``fossdive --session``
and adds a few test-only actions (slow, silent, crash, fail, event).
"""

import json
import os
import sys
import time


def send(payload):
    sys.stdout.write(json.dumps(payload, ensure_ascii=False, separators=(",", ":")) + "\n")
    sys.stdout.flush()


def log_request(request):
    path = os.environ.get("FAKE_FOSSDIVE_LOG")
    if not path:
        return
    with open(path, "a", encoding="utf-8") as handle:
        handle.write(json.dumps(request, ensure_ascii=False) + "\n")


def main():
    for raw in sys.stdin:
        line = raw.strip()
        if not line:
            continue
        request = json.loads(line)
        log_request(request)
        request_id = request.get("id")
        action = request.get("action")

        if action == "slow":
            time.sleep(float(request.get("seconds", 1.0)))
        if action == "silent":
            time.sleep(60)

        if action == "crash":
            sys.stderr.write(request.get("message", "fake crash") + "\n")
            sys.stderr.flush()
            sys.exit(int(request.get("exit_code", 7)))

        if action == "badline":
            sys.stdout.write("this is not json\n")
            sys.stdout.flush()

        if action == "event":
            send(
                {
                    "id": None,
                    "success": False,
                    "event": "emergency_stop",
                    "error": {"code": "EMERGENCY_STOP", "message": "test event"},
                }
            )

        if action == "fail" or request.get("force_fail"):
            send(
                {
                    "id": request_id,
                    "success": False,
                    "action": action,
                    "error": {
                        "code": request.get("code", "BOOM"),
                        "message": request.get("message", "forced failure"),
                    },
                }
            )
            continue

        if action == "shutdown":
            send(
                {
                    "id": request_id,
                    "success": True,
                    "action": "shutdown",
                    "shutdown": True,
                    "released_inputs": True,
                }
            )
            break

        if action == "emergency_stop":
            send(
                {
                    "id": request_id,
                    "success": True,
                    "action": "emergency_stop",
                    "emergency_stop": True,
                    "released_inputs": True,
                    "shutdown": True,
                }
            )
            break

        received = {
            key: value for key, value in request.items() if key not in ("id", "action")
        }
        send(
            {
                "id": request_id,
                "success": True,
                "action": action,
                "received": received,
                "pid": os.getpid(),
                "argv": sys.argv[1:],
            }
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
