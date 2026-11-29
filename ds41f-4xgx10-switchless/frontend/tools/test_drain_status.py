#!/usr/bin/env python3
"""Host-only test of the real HTTP and Unix listeners with dsfront's mock engine."""

import argparse
from contextlib import ExitStack
from http.client import HTTPConnection
import json
from pathlib import Path
import socket
import stat
import subprocess
import tempfile
import time


def tiny_tokenizer(path):
    # Byte-only BPE, with the mock engine's reserved EOS id.
    visible = list(range(33, 127)) + list(range(161, 173)) + list(range(174, 256))
    other = [b for b in range(256) if b not in visible]
    alphabet = visible + list(range(256, 256 + len(other)))
    path.write_text(json.dumps({
        "added_tokens": [{"id": 1, "content": "<EOS>", "special": True, "normalized": False}],
        "model": {"type": "BPE", "vocab": {chr(c): i + 2 for i, c in enumerate(alphabet)}, "merges": []},
    }))


def command(path, line):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(2)
        s.connect(str(path))
        s.sendall(line.encode() + b"\n")
        with s.makefile("r") as reply:
            return reply.read().strip()


def status(path):
    data = command(path, "status").split()
    return {key: int(value) for key, value in zip(data[::2], data[1::2], strict=True)}


def wait_for(observe, **expected):
    deadline = time.monotonic() + 10
    while True:
        try:
            seen = observe()
        except OSError as e:
            seen = {"error": str(e)}
        if all(seen.get(k) == v for k, v in expected.items()):
            return seen
        if time.monotonic() >= deadline:
            raise AssertionError(f"expected {expected}, saw {seen}")
        time.sleep(0.025)


def stop(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=2)


def run(binary, root, cleanup):
    admin, engine, tokenizer = (root / name for name in ("status.sock", "engine.sock", "tokenizer.json"))
    tiny_tokenizer(tokenizer)
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]

    def start(*args):
        proc = subprocess.Popen([binary, *args, "--tokenizer", tokenizer])
        cleanup.callback(stop, proc)

    def connect():
        h = HTTPConnection("127.0.0.1", port, timeout=10)
        cleanup.callback(h.close)
        return h

    def health():
        with socket.create_connection(("127.0.0.1", port), timeout=2):
            return {"listening": True}

    def observe():
        return status(admin)

    def body(stream):
        return json.dumps({"messages": [{"role": "user", "content": "hello"}],
                           "stream": stream, "max_tokens": 32}).encode()

    path = "/v1/chat/completions"
    start("serve", "--listen", f"127.0.0.1:{port}", "--engine-socket", engine,
          "--admin-socket", admin, "--admin-read-only", "--hold-s", "30")
    wait_for(health, listening=True)
    idle = dict(in_flight=0, waiting=0, http_active=0)
    assert wait_for(observe, **idle, http_started=0, engine=0)
    assert stat.S_IMODE(admin.stat().st_mode) == 0o600
    for verb in ("hold 0", "release"):
        assert command(admin, verb) == "error: read-only; expected status"

    h = connect()
    h.putrequest("POST", path)
    payload = body(False)
    h.putheader("Content-Length", str(len(payload)))
    h.endheaders()  # body is still pending; this must already be visible to the receipt
    wait_for(observe, in_flight=0, waiting=0, http_active=1, http_started=1)
    print("PASS incomplete HTTP body counts as active", flush=True)
    h.send(payload)
    wait_for(observe, in_flight=0, waiting=1, http_active=1, http_started=1, engine=0)
    print("PASS queued chat increments waiting", flush=True)
    start("mock-engine", "--socket", engine, "--delay-ms", "80")
    wait_for(observe, in_flight=1, waiting=0, http_active=1, http_started=1, engine=1)
    print("PASS admitted chat increments in_flight", flush=True)
    response = h.getresponse()
    assert response.status == 200
    assert json.loads(response.read())["choices"][0]["message"]["content"] == "Mock reply to: hello"
    wait_for(observe, **idle, http_started=1, engine=1)
    print("PASS completed chat decrements in_flight and http_active", flush=True)

    stream = connect()
    stream.request("POST", path, body(True))
    response = stream.getresponse()
    assert response.status == 200
    wait_for(observe, in_flight=1, waiting=0, http_active=1, http_started=2, engine=1)
    assert b"data: [DONE]" in response.read()
    wait_for(observe, **idle, http_started=2, engine=1)
    print("PASS SSE worker remains counted through completion", flush=True)
    print("PASS read-only socket and 0600 mode", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--scratch", type=Path, required=True, help="existing local scratch directory")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="dsf-", dir=args.scratch.resolve()) as directory, ExitStack() as cleanup:
        run(args.binary.resolve(), Path(directory), cleanup)


if __name__ == "__main__":
    main()
