"""Serve only the inspector and its recorded public evidence on loopback."""

import argparse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[1]


class InspectorHandler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=str(ROOT), **kwargs)

    def is_allowed(self):
        path = unquote(urlsplit(self.path).path).lstrip("/")
        if not path:
            path = "index.html"
        target = (ROOT / path).resolve()
        allowed = path == "index.html" or path in ("data/asset-manifest.json", "stage/index.html") or path.startswith(
            ("web/", "evidence/", "data/assets/")
        )
        if not allowed or not target.is_relative_to(ROOT) or not target.is_file():
            self.send_error(404)
            return False
        return True

    def do_GET(self):
        if self.is_allowed():
            super().do_GET()

    def do_HEAD(self):
        if self.is_allowed():
            super().do_HEAD()

    def end_headers(self):
        self.send_header("Cache-Control", "no-cache")
        self.send_header("X-Content-Type-Options", "nosniff")
        super().end_headers()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=8443)
    args = parser.parse_args()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), InspectorHandler)
    print(f"Recorded trace inspector: http://127.0.0.1:{args.port}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
