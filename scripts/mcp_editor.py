#!/usr/bin/env python3
"""Bridge a standard MCP stdio client to SueviteEditor's loopback TCP transport.

Run the editor first, then configure the MCP client to launch this script. The bridge
sends the editor's access token, then forwards bytes without interpreting or executing
commands; logs go only to stderr. It carries the plain command protocol as well:

    echo '{"command": "scene.info"}' | python3 scripts/mcp_editor.py
"""
import argparse
import json
import os
from pathlib import Path
import socket
import sys
import threading
import time


def user_data_directory():
    """Where Suevite keeps per-user data: Platform::GetUserDataDirectory in Suevite/Source/Suevite/Core/Platform.cpp."""
    if override := os.environ.get("SUEVITE_USER_DATA_DIR"):
        return Path(override)
    if sys.platform == "win32":
        return Path(os.environ["APPDATA"])
    if sys.platform == "darwin":
        return Path.home() / "Library" / "Application Support"
    data = os.environ.get("XDG_DATA_HOME", "")
    return Path(data) if os.path.isabs(data) else Path.home() / ".local" / "share"


def authenticate(connection, port):
    """Sends the token of the editor on this port. Its reply comes once the editor serves this connection."""
    file = user_data_directory() / "SueviteEditor" / "Automation" / f"{port}.token"
    try:
        token = file.read_text(encoding="utf-8").strip()
    except OSError as error:
        raise OSError(f"cannot read the editor's access token: {error}. Does the editor run as another user, or with another SUEVITE_USER_DATA_DIR?") from error
    connection.sendall(json.dumps({"auth": token}).encode() + b"\n")
    reply = b""
    connection.settimeout(5)
    while not reply.endswith(b"\n"):
        try:
            # One byte at a time: what follows the reply belongs to the client.
            byte = connection.recv(1)
        except socket.timeout:  # Only since Python 3.10 the same as TimeoutError.
            print("suevite editor MCP: waiting for the editor: it is busy, or serves another client (one at a time)", file=sys.stderr)
            connection.settimeout(None)
            continue
        if not byte:
            raise OSError("the editor closed the connection instead of accepting its access token")
        reply += byte
    answer = json.loads(reply)
    if not answer.get("ok"):
        raise OSError(answer.get("error", "the editor refused its access token"))
    connection.settimeout(None)


def connect(port):
    """An authenticated connection. Tries twice: an editor that is just starting listens before its token is in the file."""
    for last in (False, True):
        connection = socket.create_connection(("127.0.0.1", port), timeout=10)
        try:
            authenticate(connection, port)
            return connection
        except (OSError, ValueError):
            connection.close()
            if last:
                raise
            time.sleep(1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=7420)
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("port must be in [1, 65535]")
    try:
        with connect(args.port) as connection:
            errors = []
            input_closed = threading.Event()

            def send():
                try:
                    while chunk := sys.stdin.buffer.read1(65536):
                        connection.sendall(chunk)
                    input_closed.set()
                    connection.shutdown(socket.SHUT_WR)
                except OSError as error:
                    errors.append(error)
                    try:
                        connection.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass  # Peer closure already wakes the receiver.

            # A peer disconnect must let the process exit even if the client still holds stdin open.
            sender = threading.Thread(target=send, daemon=True)
            sender.start()
            while chunk := connection.recv(65536):
                sys.stdout.buffer.write(chunk)
                sys.stdout.buffer.flush()
            if not input_closed.is_set() and not errors:
                raise OSError("editor disconnected while the MCP client was still connected")
            if errors:
                raise errors[0]
    except (OSError, ValueError, KeyError) as error:
        print(f"suevite editor MCP: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
