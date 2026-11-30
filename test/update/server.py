"""Místní server pro test kontroly nové verze (jen 127.0.0.1, jen testovací build).

  python -I server.py <port> <složka>

/ok, /old, /bad, /big: obsah souborů ok.update, old.update, bad.update, big.update ze složky
/redirect: 302 na /ok, /loop: nekonečné přesměrování, /404: stav 404, /html: stav 200 s HTML
"""
import http.server
import os
import sys

PORT = int(sys.argv[1])
DIR = sys.argv[2]


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send(self, code, body=b"", ctype="application/octet-stream", extra=None):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        p = self.path.strip("/")
        if self.headers.get("Cookie") or self.headers.get("Authorization"):
            return self.send(400, b"cookie or auth sent")
        if p in ("ok", "old", "bad", "big"):
            with open(os.path.join(DIR, p + ".update"), "rb") as f:
                return self.send(200, f.read())
        if p == "redirect":
            return self.send(302, extra={"Location": "/ok", "Set-Cookie": "t=1"})
        if p == "loop":
            return self.send(302, extra={"Location": "/loop"})
        if p == "html":
            return self.send(200, b"<html><body>captive portal</body></html>\n", "text/html")
        return self.send(404, b"not found")


http.server.ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()
