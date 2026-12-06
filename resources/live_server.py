import functools
import hashlib
import http.server
import os
import sys
import urllib.parse

root = os.path.realpath(sys.argv[1])


def revision():
    entries = []
    for directory, names, files in os.walk(root):
        names[:] = [n for n in names if n not in ('.git', 'node_modules')]
        for name in files:
            try:
                path = os.path.join(directory, name)
                stat = os.stat(path)
                entries.append((path, stat.st_mtime_ns, stat.st_size))
            except OSError:
                pass
    return hashlib.sha256(repr(sorted(entries)).encode()).hexdigest().encode()


class Handler(http.server.SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path == '/__nebula_live_revision':
            data = revision()
            self.send_response(200)
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Content-Length', str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        path = self.translate_path(urllib.parse.urlsplit(self.path).path)
        if os.path.isfile(path) and path.lower().endswith(('.html', '.htm')):
            try:
                with open(path, 'rb') as f:
                    data = f.read()
                data += b'''<script>(()=>{let last;setInterval(async()=>{try{let r=await fetch('/__nebula_live_revision',{cache:'no-store'}),v=await r.text();if(last!==undefined&&last!==v)location.reload();last=v}catch(e){}},1000)})()</script>'''
                self.send_response(200)
                self.send_header('Content-Type', 'text/html; charset=utf-8')
                self.send_header('Cache-Control', 'no-store')
                self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                self.wfile.write(data)
            except OSError:
                self.send_error(404)
            return
        super().do_GET()


server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Handler, directory=root))
print(server.server_port, flush=True)
server.serve_forever()
