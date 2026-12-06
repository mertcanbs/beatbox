#!/usr/bin/env python3
"""Local recorder for the golden test set.

    python3 tools/take-recorder/server.py
    open http://localhost:8765

Each take is saved as testdata/takes/take-NNN.wav plus take-NNN.json.
"""
import argparse
import io
import json
import re
import wave
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
ID_RE = re.compile(r"take-\d{3,}")
MAX_BODY = 64 * 1024 * 1024
META_FIELDS = {"said": str, "hits": list, "bpm": (int, float, type(None)), "notes": str, "mic": str}


class Handler(BaseHTTPRequestHandler):
    takes_dir: Path
    allowed_hosts: set

    def log_message(self, fmt, *args):
        pass

    def _send(self, status, body=b"", ctype="application/json"):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, status, obj):
        self._send(status, json.dumps(obj).encode())

    def _trusted(self):
        # Any web page can reach a localhost server; only accept requests made from our own page.
        if self.headers.get("Host") not in self.allowed_hosts:
            return False
        origin = self.headers.get("Origin")
        return origin is None or origin.removeprefix("http://") in self.allowed_hosts

    def _body(self):
        length = int(self.headers.get("Content-Length") or 0)
        if not 0 < length <= MAX_BODY:
            return None
        return self.rfile.read(length)

    def _take_id(self, prefix, suffix=""):
        path = self.path.split("?", 1)[0]
        if not (path.startswith(prefix) and path.endswith(suffix)):
            return None
        take_id = path[len(prefix):len(path) - len(suffix)]
        return take_id if ID_RE.fullmatch(take_id) else None

    def _read_meta(self, take_id):
        try:
            return json.loads((self.takes_dir / f"{take_id}.json").read_text())
        except (OSError, ValueError):
            return {"id": take_id}

    def _write_meta(self, meta):
        path = self.takes_dir / f"{meta['id']}.json"
        path.write_text(json.dumps(meta, indent=2, ensure_ascii=False) + "\n")

    def do_GET(self):
        if not self._trusted():
            return self._json(403, {"error": "forbidden"})
        path = self.path.split("?", 1)[0]
        if path == "/":
            return self._send(200, (HERE / "index.html").read_bytes(), "text/html; charset=utf-8")
        if path == "/api/takes":
            ids = sorted(p.stem for p in self.takes_dir.glob("take-*.wav"))
            return self._json(200, [self._read_meta(i) for i in ids])
        take_id = self._take_id("/takes/", ".wav")
        wav = self.takes_dir / f"{take_id}.wav"
        if take_id and wav.is_file():
            return self._send(200, wav.read_bytes(), "audio/wav")
        self._json(404, {"error": "not found"})

    def do_POST(self):
        if not self._trusted():
            return self._json(403, {"error": "forbidden"})
        if self.path != "/api/takes":
            return self._json(404, {"error": "not found"})
        body = self._body()
        if body is None:
            return self._json(400, {"error": "empty or oversized body"})
        try:
            with wave.open(io.BytesIO(body)) as w:
                rate, frames, channels = w.getframerate(), w.getnframes(), w.getnchannels()
        except (wave.Error, EOFError):
            return self._json(400, {"error": "not a PCM WAV file"})
        if channels != 1 or frames == 0:
            return self._json(400, {"error": "expected non-empty mono audio"})

        existing = [int(p.stem.split("-")[1]) for p in self.takes_dir.glob("take-*.wav")]
        take_id = f"take-{max(existing, default=0) + 1:03d}"
        (self.takes_dir / f"{take_id}.wav").write_bytes(body)
        meta = {
            "id": take_id,
            "said": "",
            "hits": [],
            "bpm": None,
            "notes": "",
            "mic": "",
            "sampleRate": rate,
            "durationSec": round(frames / rate, 3),
            "createdAt": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        }
        self._write_meta(meta)
        self._json(201, meta)

    def do_PUT(self):
        if not self._trusted():
            return self._json(403, {"error": "forbidden"})
        take_id = self._take_id("/api/takes/")
        if not take_id or not (self.takes_dir / f"{take_id}.wav").is_file():
            return self._json(404, {"error": "not found"})
        try:
            incoming = json.loads(self._body() or b"")
        except ValueError:
            return self._json(400, {"error": "invalid JSON"})
        if not isinstance(incoming, dict):
            return self._json(400, {"error": "expected an object"})
        meta = self._read_meta(take_id)
        for key, kind in META_FIELDS.items():
            if key in incoming:
                if not isinstance(incoming[key], kind) or isinstance(incoming[key], bool):
                    return self._json(400, {"error": f"bad type for {key}"})
                meta[key] = incoming[key]
        if not all(isinstance(h, str) for h in meta.get("hits", [])):
            return self._json(400, {"error": "hits must be strings"})
        self._write_meta(meta)
        self._json(200, meta)

    def do_DELETE(self):
        if not self._trusted():
            return self._json(403, {"error": "forbidden"})
        take_id = self._take_id("/api/takes/")
        if not take_id:
            return self._json(404, {"error": "not found"})
        for ext in ("wav", "json"):
            (self.takes_dir / f"{take_id}.{ext}").unlink(missing_ok=True)
        self._json(200, {"deleted": take_id})


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--dir", type=Path, default=HERE.parents[1] / "testdata" / "takes")
    args = parser.parse_args()

    args.dir.mkdir(parents=True, exist_ok=True)
    Handler.takes_dir = args.dir
    Handler.allowed_hosts = {f"localhost:{args.port}", f"127.0.0.1:{args.port}"}
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"Take recorder: http://localhost:{args.port}\nSaving to:     {args.dir}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
