#!/usr/bin/env python3
import http.server, os, sys

class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

Handler.extensions_map[".wasm"] = "application/wasm"
root = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "build", "web", "out")
port = int(sys.argv[1]) if len(sys.argv) > 1 else 8040
os.chdir(root)
print(f"http://localhost:{port}/  ({os.path.abspath(root)})")
http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
