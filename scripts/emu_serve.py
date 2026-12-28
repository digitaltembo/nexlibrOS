#!/usr/bin/env python3
"""Serve the local emulator page on this computer only.

    python3 scripts/emu_serve.py WEB_DIR PORT [PAGE_TO_OPEN]

Python's own http.server can hang on a DNS lookup when bound to an address, and lets the browser
reuse an old copy of a rebuilt file; this one does neither.
"""

import functools
import http.server
import socketserver
import sys
import webbrowser


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_request(self, code="-", size="-"):
        pass


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__.split("\n\n")[1])
    web, port = sys.argv[1], int(sys.argv[2])
    try:
        server = Server(("127.0.0.1", port), functools.partial(Handler, directory=web))
    except OSError as e:
        sys.exit(f"emu_serve: port {port}: {e.strerror} (set EMU_PORT to use another)")
    url = f"http://127.0.0.1:{port}/" + (sys.argv[3] if len(sys.argv) == 4 else "")
    print(f"{url}  (Ctrl-C stops it)", flush=True)
    if len(sys.argv) == 4:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
