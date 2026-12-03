#!/usr/bin/env python3
"""Serves this folder on localhost for the web UI.

Each response tells the browser to check for a newer file before using its
cached copy, so a reload after an update never runs stale modules.

    python3 web/serve.py [port]      (default 8017)
"""
import functools
import http.server
import pathlib
import sys


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()


port = int(sys.argv[1]) if len(sys.argv) > 1 else 8017
handler = functools.partial(Handler, directory=str(pathlib.Path(__file__).parent))
with http.server.ThreadingHTTPServer(("127.0.0.1", port), handler) as server:
    print(f"fosscope web UI at http://localhost:{port}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
