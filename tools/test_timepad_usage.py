"""Windows CI test for timepad-usage.ps1 (run with Windows PowerShell 5.1)."""
import http.server, json, os, pathlib, subprocess, tempfile, threading, urllib.parse

got = []
class H(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        got.append((self.path, self.rfile.read(int(self.headers['Content-Length'])).decode()))
        self.send_response(200); self.end_headers(); self.wfile.write(b'ok')
    def log_message(self, *a): pass
srv = http.server.HTTPServer(('127.0.0.1', 0), H)
threading.Thread(target=srv.serve_forever, daemon=True).start()

home = pathlib.Path(tempfile.mkdtemp()) / 'Some User'
(home / '.claude').mkdir(parents=True)
cfg = home / '.claude' / 'settings.json'
orig = {'model': 'opus', 'permissions': {'allow': ['Bash(ls)']}, 'hooks': {'Stop': [{'hooks': [{'type': 'command', 'command': 'a && b'}]}]}}
cfg.write_text(json.dumps(orig), encoding='utf-8')
env = dict(os.environ, USERPROFILE=str(home))
ps = ['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', 'tools/timepad-usage.ps1']
def install(ip): return subprocess.run(ps + ['-Install', ip], env=env, capture_output=True, text=True)

assert install('not-an-ip').returncode == 1
for _ in range(2):                       # second run = re-install with same target
    r = install('127.0.0.1'); print(r.stdout, r.stderr); assert r.returncode == 0
new = json.loads(cfg.read_bytes().decode('utf-8'))
line = new.pop('statusLine')
assert new == orig, new
assert line['command'].endswith('-Ip 127.0.0.1')
line['command'] += ':%d' % srv.server_port   # port 80 is reserved on CI runners
print(line)

def run(shell, payload):
    return subprocess.run(shell + [line['command']], env=env, input=json.dumps(payload), capture_output=True, text=True)
full = {'rate_limits': {'five_hour': {'used_percentage': 23.5, 'resets_at': 1738425600}, 'seven_day': {'used_percentage': 0, 'resets_at': 1738857600}}}
bash = r'C:\Program Files\Git\bin\bash.exe'
for shell in (['powershell', '-NoProfile', '-Command'], [bash, '-c']):
    got.clear()
    r = run(shell, full); print(repr(r.stdout), repr(r.stderr), got)
    assert r.stdout.strip() == '5h 24% | week 0%'
    assert got[0][0] == '/claude'
    assert dict(urllib.parse.parse_qsl(got[0][1])) == {'h5': '24', 'h5r': '1738425600', 'd7': '0', 'd7r': '1738857600'}
got.clear()
r = run([bash, '-c'], {'model': {}}); assert 'waiting' in r.stdout and not got, (r, got)

cfg.write_text(json.dumps({'statusLine': {'type': 'command', 'command': 'mine'}}))
assert install('127.0.0.1').returncode == 1 and json.loads(cfg.read_text())['statusLine']['command'] == 'mine'
print('all ok')
