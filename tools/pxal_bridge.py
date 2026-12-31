#!/usr/bin/env python3
"""HTTP bridge and offline GitHub mock for the PoternX App Installer (pxal).

The PoternX guest has raw TCP but no TLS, while GitHub's API is HTTPS.  Run
this on the host at 10.0.2.2 (the guest's default gateway) in proxy mode to
let `pxal` inside PoternX reach GitHub:

    python3 tools/pxal_bridge.py proxy --host 10.0.2.2 --port 8765

For offline verification, mock mode serves GitHub-shaped API responses from
a local fixture tree created by tools/mkpxal_fixture.py:

    python3 tools/mkpxal_fixture.py --out /tmp/pxal-fixtures
    python3 tools/pxal_bridge.py mock --host 127.0.0.1 --port 8765 \
        --fixtures /tmp/pxal-fixtures

Both modes serve under the /github prefix, matching PXAL_API_BASE.
"""
import argparse
import base64
import hashlib
import json
import os
import subprocess
import sys
import threading
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PREFIX = "/github"
API = "https://api.github.com"
TOKEN = os.environ.get("GITHUB_TOKEN") or os.environ.get("GH_TOKEN") or ""


def send_json(handler, code, obj):
    data = json.dumps(obj).encode("utf-8")
    handler.send_response(code)
    handler.send_header("Content-Type", "application/json")
    handler.send_header("Content-Length", str(len(data)))
    handler.end_headers()
    handler.wfile.write(data)


def send_bytes(handler, code, data, ctype="application/octet-stream"):
    handler.send_response(code)
    handler.send_header("Content-Type", ctype)
    handler.send_header("Content-Length", str(len(data)))
    handler.end_headers()
    handler.wfile.write(data)


class Fixture:
    """Read-only mock GitHub backed by <fixtures>/<user>/<repo>/."""

    def __init__(self, root):
        self.root = os.path.abspath(root)

    def repo_dir(self, user, repo):
        if ".." in user or ".." in repo or "/" in user or "/" in repo:
            return None
        d = os.path.join(self.root, user, repo)
        return d if os.path.isdir(d) else None

    def version(self, d):
        try:
            with open(os.path.join(d, "pxac.toml"), "r", encoding="utf-8") as f:
                for line in f:
                    if line.strip().startswith("version"):
                        return line.split("=", 1)[1].strip().strip('"')
        except OSError:
            pass
        return "0.1.0"

    def dist_files(self, d):
        dist = os.path.join(d, "dist")
        if not os.path.isdir(dist):
            return []
        return sorted(n for n in os.listdir(dist) if os.path.isfile(os.path.join(dist, n)))

    def release(self, user, repo):
        d = self.repo_dir(user, repo)
        if not d:
            return None
        assets = []
        for name in self.dist_files(d):
            assets.append({
                "name": name,
                "size": os.path.getsize(os.path.join(d, "dist", name)),
                "browser_download_url": "%s%s/repos/%s/%s/releases/assets/%s"
                                        % (PREFIX, "", user, repo, name),
            })
        return {
            "tag_name": "v" + self.version(d),
            "name": repo + " v" + self.version(d),
            "draft": False,
            "prerelease": False,
            "assets": assets,
        }

    def serve(self, handler, path):
        parts = [urllib.parse.unquote(p) for p in path.strip("/").split("/")]
        if parts[:1] != ["repos"] or len(parts) < 3:
            return False
        user, repo, action = parts[1], parts[2], parts[3] if len(parts) > 3 else ""
        d = self.repo_dir(user, repo)
        if not d:
            send_json(handler, 404, {"message": "Not Found"})
            return True

        if action == "contents" and len(parts) >= 5 and parts[4] == "pxac.toml":
            try:
                with open(os.path.join(d, "pxac.toml"), "rb") as f:
                    content = f.read()
            except OSError:
                send_json(handler, 404, {"message": "Not Found"})
                return True
            send_json(handler, 200, {
                "name": "pxac.toml", "path": "pxac.toml",
                "encoding": "base64", "content": base64.b64encode(content).decode("ascii"),
                "size": len(content), "type": "file",
            })
            return True

        if action == "releases" and len(parts) >= 5 and parts[4] == "latest":
            send_json(handler, 200, self.release(user, repo))
            return True

        if action == "releases" and len(parts) >= 6 and parts[4] == "assets":
            name = parts[5]
            p = os.path.join(d, "dist", name)
            if not os.path.isfile(p) or os.path.basename(name) != name:
                send_json(handler, 404, {"message": "Not Found"})
                return True
            with open(p, "rb") as f:
                send_bytes(handler, 200, f.read())
            return True

        send_json(handler, 404, {"message": "Not Found"})
        return True


class Proxy:
    """Forward /github/... to api.github.com over HTTPS using Python ssl."""

    def __init__(self):
        self.lock = threading.Lock()
        self.asset_cache = {}

    def resolve_asset(self, user, repo, name):
        key = (user, repo, name)
        with self.lock:
            if key in self.asset_cache:
                return self.asset_cache[key]
        req = urllib.request.Request("%s/repos/%s/%s/releases/latest" % (API, user, repo))
        if TOKEN:
            req.add_header("Authorization", "Bearer " + TOKEN)
        req.add_header("User-Agent", "pxal-bridge/0.1")
        with urllib.request.urlopen(req, timeout=30) as r:
            rel = json.loads(r.read().decode("utf-8"))
        url = None
        for a in rel.get("assets", []):
            if a.get("name") == name:
                url = a.get("browser_download_url")
                break
        with self.lock:
            self.asset_cache[key] = url
        return url

    def serve(self, handler, path):
        parts = [urllib.parse.unquote(p) for p in path.strip("/").split("/")]
        url = API + "/" + "/".join(parts)
        accept = "application/vnd.github+json"
        if len(parts) >= 6 and parts[3] == "releases" and parts[4] == "assets":
            asset_url = self.resolve_asset(parts[1], parts[2], parts[5])
            if not asset_url:
                send_json(handler, 404, {"message": "asset not found"})
                return True
            url = asset_url
            accept = "application/octet-stream"
        req = urllib.request.Request(url)
        if TOKEN and "api.github.com" in url:
            req.add_header("Authorization", "Bearer " + TOKEN)
        req.add_header("Accept", accept)
        req.add_header("User-Agent", "pxal-bridge/0.1")
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                send_bytes(handler, r.status, r.read(),
                           r.headers.get("Content-Type", accept))
        except urllib.error.HTTPError as e:
            send_bytes(handler, e.code, e.read(), "application/json")
        except Exception as e:
            send_json(handler, 502, {"message": str(e)})
        return True


def make_handler(backend):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):
            sys.stderr.write("pxal_bridge: " + (fmt % args) + "\n")

        def do_GET(self):
            path = urllib.parse.urlsplit(self.path).path
            if path == PREFIX or path == PREFIX + "/":
                send_json(self, 200, {"service": "pxal-bridge", "mode": backend.name})
                return
            if path.startswith(PREFIX + "/"):
                sub = path[len(PREFIX):]
                if backend.serve(self, sub):
                    return
                if isinstance(backend, Proxy):
                    return  # Proxy.serve already answered
            send_json(self, 404, {"message": "Not Found"})

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("mode", choices=["mock", "proxy"])
    ap.add_argument("--host", default="10.0.2.2")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--fixtures", default="/tmp/poternx-pxal-fixtures")
    args = ap.parse_args()
    backend = Fixture(args.fixtures) if args.mode == "mock" else Proxy()
    backend.name = args.mode
    srv = ThreadingHTTPServer((args.host, args.port), make_handler(backend))
    print("pxal_bridge (%s) listening on http://%s:%d%s"
          % (args.mode, args.host, args.port, PREFIX), flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
