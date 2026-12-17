"""Windows host integration check. Pass full and compact dashboard packages."""
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from threading import Thread

from run_https_tests import build
from run_pinshell_tests import DEV_STORE_ID

FULL = "org.pinstant.dashboard"
MINI = "org.pinstant.minimal-dash"


class Store(BaseHTTPRequestHandler):
    def do_GET(self):
        p = self.server
        route = self.path.split("?")[0]
        if route == "/files/package":
            data = p.payload
        elif route == "/api/v1/games":
            data = {"games":[{"id":p.target, "title":"Dashboard", "type":"shell",
                              "latest_version":p.version, "category":"Dashboards"}], "pages":1}
        elif route == "/api/v1/system/updates":
            assert "channel=stable" in self.path
            data = {"shell":{"id":p.target,"latest":{"version":p.version,
                    "full":{"url":"/files/package","size":len(p.payload),"sha256":p.sha}}}}
        else:
            data = {}
        if not isinstance(data, bytes):
            data = json.dumps(data).encode()
        self.send_response(200)
        self.send_header("Content-Length",str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def run(args):
    exe = build(str(Path(__file__).with_name("test_dashboard.c")), "dashboard_test", shell=True)
    packages = [Path(a) for a in args]
    assert len(packages)==2
    with ThreadingHTTPServer(("127.0.0.1",0),Store) as server, tempfile.TemporaryDirectory() as tmp:
        Thread(target=server.serve_forever,daemon=True).start()
        system,card = Path(tmp)/"system",Path(tmp)/"card"
        system.mkdir()
        (card/"pinstant/games").mkdir(parents=True)
        (system/"stores.json").write_text(json.dumps([dict(id=DEV_STORE_ID, enabled=True,
             name="Test Store", url="http://127.0.0.1:%d" % server.server_port)]))
        choice = system/"shell.json"
        choice.write_text(json.dumps(dict(shell=FULL, version="latest")))
        def check(target, mode):
            server.target=target
            subprocess.run([exe,str(card),target,mode], env=dict(os.environ, PINHOST_SYS=str(system)),
                           timeout=55, check=True)
            assert not (card/"pinstant/games"/target).exists()
            print("PASS",target,mode,flush=True)
        for target, src in zip((FULL,MINI),packages):
            server.payload=src.read_bytes()
            server.version=int(src.name.split("-")[-1].split(".")[0])
            server.sha=hashlib.sha256(server.payload).hexdigest()
            if target==MINI:
                server.sha="0"*64
                check(target,"wrong-hash")
                server.sha=hashlib.sha256(server.payload).hexdigest()
                check("org.pinstant.wrong","wrong-id")
                assert not (system/"shells"/target/str(server.version)).exists()
            check(target,"install")
            assert json.loads(choice.read_text())["shell"]==FULL
            path=system/"shells"/target/str(server.version)
            manifest=json.loads((path/"manifest.json").read_text())
            assert manifest["type"]=="shell" and manifest["id"]==target
            for f in manifest["files"]:
                assert hashlib.sha256((path/f["path"]).read_bytes()).hexdigest()==f["sha256"]
        for target in (MINI,FULL):
            check(target,"select")
            assert json.loads(choice.read_text())["shell"]==target
        server.shutdown()


if __name__=="__main__":
    run(sys.argv[1:])
