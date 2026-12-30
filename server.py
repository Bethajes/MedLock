#!/usr/bin/env python3
"""MedLock dashboard server. Run: python3 server.py   Then open http://localhost:8000

ntfy.sh does not accept messages sent by web pages, and asks sites to publish from their
own server instead. This is that server: it serves the dashboard and passes signed
commands on. It listens on this computer only and needs nothing but Python 3.
"""
import json
import os
import re
import sys
import urllib.error
import urllib.request
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

BRIDGE = os.environ.get('MEDLOCK_BRIDGE', 'https://ntfy.sh')
CHANNEL = re.compile(r'[A-Za-z0-9_-]{8,50}')
COMMAND = re.compile(r'ML (LOCK|UNLOCK|STATUS|WARN\d{1,2}) \d{1,9} \d{8}')


class Handler(SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header('Cache-Control', 'no-cache')
        super().end_headers()

    def answer(self, code, **data):
        body = json.dumps(data).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if self.path != '/send':
            return self.answer(404, error='not found')
        # Only this dashboard may use it, not another website open in the same browser.
        port = self.server.server_address[1]
        hosts = (f'localhost:{port}', f'127.0.0.1:{port}')
        host = self.headers.get('Host', '')
        if host not in hosts or self.headers.get('Origin') != 'http://' + host:
            return self.answer(403, error='not allowed')
        try:
            size = int(self.headers.get('Content-Length', 0))
            if not 0 < size <= 500:
                raise ValueError
            data = json.loads(self.rfile.read(size))
            channel, text = data['channel'], data['text']
            if not (CHANNEL.fullmatch(channel) and COMMAND.fullmatch(text)):
                raise ValueError
        except (ValueError, KeyError, TypeError):
            return self.answer(400, error='bad command')
        req = urllib.request.Request(f'{BRIDGE}/{channel}', data=text.encode(), method='POST',
                                     headers={'Title': 'dashboard', 'User-Agent': 'medlock-dashboard'})
        try:
            with urllib.request.urlopen(req, timeout=15) as r:
                r.read()
        except urllib.error.HTTPError as e:
            return self.answer(502, bridge=e.code)
        except OSError:
            return self.answer(502, bridge=0)
        self.answer(200, ok=True)


if __name__ == '__main__':
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8000
    here = os.path.dirname(os.path.abspath(__file__))
    try:
        server = ThreadingHTTPServer(('127.0.0.1', port), partial(Handler, directory=here))
    except OSError:
        sys.exit(f'Port {port} is in use. Stop the old server first: press Ctrl+C in its terminal.')
    print(f'MedLock dashboard: http://localhost:{port}   (Ctrl+C stops it)')
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
