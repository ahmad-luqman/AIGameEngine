"""Keeps an agent's session to its own folder and the model's API, so it can read neither the checks nor the web (macOS).

A Seatbelt profile, inherited by everything the session starts, closes the user's home folder but for what Claude Code needs
to run and sign in, and all of the network but this computer. The API is reached through a proxy here, which passes only
the hosts of the API."""

import select
import socket
import socketserver
import threading
from pathlib import Path

API_HOSTS = ("anthropic.com", "claude.com", "claude.ai")


class ProxyHandler(socketserver.StreamRequestHandler):
    def handle(self):
        words = self.rfile.readline(4096).decode("latin-1").split()
        while self.rfile.readline(65536) not in (b"\r\n", b"\n", b""):
            pass
        host, _, port = words[1].rpartition(":") if len(words) > 1 else ("", "", "")
        allowed = len(words) > 1 and words[0] == "CONNECT" and port == "443" and any(host == name or host.endswith("." + name) for name in API_HOSTS)
        if not allowed:
            self.server.refused.append(" ".join(words[:2]))
            self.wfile.write(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
            return
        try:
            with socket.create_connection((host, 443), timeout=30) as upstream:
                self.wfile.write(b"HTTP/1.1 200 Connection established\r\n\r\n")
                ends = {self.connection: upstream, upstream: self.connection}
                while True:
                    for ready in select.select(list(ends), [], [])[0]:
                        data = ready.recv(65536)
                        if not data:
                            return
                        ends[ready].sendall(data)
        except OSError:
            # Either end closed the connection; the client tries again if it needs to.
            return


class Proxy(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self):
        super().__init__(("127.0.0.1", 0), ProxyHandler)
        self.refused = []
        threading.Thread(target=self.serve_forever, daemon=True).start()

    @property
    def url(self):
        return f"http://127.0.0.1:{self.server_address[1]}"


def quoted(path):
    return '"' + str(path).replace("\\", "\\\\").replace('"', '\\"') + '"'


# In Claude Code's own folder, what tells of this user's other work, this repository's sessions and memory included.
PRIVATE = ["projects", "CLAUDE.md", "RTK.md", "history.jsonl", "plans", "file-history", "todos", "tasks", "agents", "skills", "commands", "plugins", "rules",
           "paste-cache", "jobs", "downloads", "backups"]
# What later sessions of the user obey.
SETTINGS = ["settings.json", "settings.local.json", "hooks"]


def profile(work, hidden):
    """`work` is the only folder the session may change, `hidden` folders it must not read wherever they are."""
    home = Path.home().resolve()
    # Claude Code's program, its sign-in and its own state.
    needed = [home / ".claude", home / ".claude.json", home / ".local", home / "Library/Keychains", home / "Library/Preferences", home / "Library/Caches"]
    written = [home / ".claude", home / "Library/Keychains", home / "Library/Caches", work, "/private/tmp", "/private/var/folders", "/dev"]
    # The last rule that matches wins, but only among rules for the same operation: one for file-read* does not undo one for
    # file-read-data. So reading is always file-read-data here, and names and sizes stay visible.
    closed = [Path(path).resolve() for path in [*(home / ".claude" / name for name in PRIVATE), *hidden]]
    return "\n".join([
        "(version 1)", "(allow default)",
        "(deny network-outbound)", '(allow network-outbound (remote ip "localhost:*") (remote unix-socket))',
        f"(deny file-read-data (subpath {quoted(home)}))",
        *(f"(allow file-read-data (subpath {quoted(path)}))" for path in needed),
        f"(allow file-read-data (literal {quoted(home)}))",
        "(deny file-write*)",
        *(f"(allow file-write* (subpath {quoted(path)}))" for path in written),
        # Written beside itself first, then renamed.
        f"(allow file-write* (prefix {quoted(home / '.claude.json')}))",
        *(f"(deny file-read-data (subpath {quoted(path)}))" for path in closed),
        *(f"(deny file-write* (subpath {quoted(path)}))" for path in [*closed, *(home / ".claude" / name for name in SETTINGS)]),
        f"(allow file-read-data (subpath {quoted(work)}))", f"(allow file-write* (subpath {quoted(work)}))"])
