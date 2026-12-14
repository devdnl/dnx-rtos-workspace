#!/usr/bin/env python3
"""Mock of a Tuya LAN device (protocols 3.3 and 3.4) for tests of the tuya library.

Usage: mock_tuya_device.py <port> <version 3.3|3.4> <device_id> <local_key>

TUYA_MOCK_NOACK=1: control is confirmed by a status report only (no empty ack).

It is verified against the TinyTuya client, then used to test the C client.
"""
import hmac
import hashlib
import json
import os
import socket
import struct
import sys
import time
import zlib

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

PREFIX = 0x000055AA
SUFFIX = 0x0000AA55


def aes(key, data, encrypt):
    c = Cipher(algorithms.AES(key), modes.ECB())
    op = c.encryptor() if encrypt else c.decryptor()
    return op.update(data) + op.finalize()


def pad(b):
    n = 16 - len(b) % 16
    return b + bytes([n]) * n


def unpad(b):
    return b[: -b[-1]]


def recvn(conn, n):
    buf = b""
    while len(buf) < n:
        chunk = conn.recv(n - len(buf))
        if not chunk:
            raise EOFError
        buf += chunk
    return buf


class Device:
    def __init__(self, version, dev_id, key):
        self.v34 = version == "3.4"
        self.ver = version.encode()
        self.dev_id = dev_id
        self.local_key = key
        self.dps = {"1": False, "9": 0, "38": "memory"}
        self.seq = 100

    # ---- frame helpers -------------------------------------------------
    def pack(self, cmd, payload, key, ver_hdr=False, retcode=0):
        """payload: plaintext bytes ('' -> no payload)."""
        if payload:
            if self.v34:
                inner = (self.ver + b"\0" * 12 if ver_hdr else b"") + payload
                body = aes(key, pad(inner), True)
            else:
                body = (self.ver + b"\0" * 12 if ver_hdr else b"") + aes(key, pad(payload), True)
        else:
            body = b""
        body = struct.pack(">I", retcode) + body
        tail = 36 if self.v34 else 8
        self.seq += 1
        head = struct.pack(">4I", PREFIX, self.seq, cmd, len(body) + tail)
        frame = head + body
        if self.v34:
            frame += hmac.new(key, frame, hashlib.sha256).digest()
        else:
            frame += struct.pack(">I", zlib.crc32(frame) & 0xFFFFFFFF)
        return frame + struct.pack(">I", SUFFIX)

    def unpack(self, conn, key):
        head = recvn(conn, 16)
        prefix, seq, cmd, length = struct.unpack(">4I", head)
        assert prefix == PREFIX, "bad prefix"
        body = recvn(conn, length)
        tail = 36 if self.v34 else 8
        payload = body[: length - tail]
        chk = body[length - tail : length - 4]
        suffix = struct.unpack(">I", body[-4:])[0]
        assert suffix == SUFFIX, "bad suffix"
        if self.v34:
            assert hmac.new(key, head + payload, hashlib.sha256).digest() == chk, "bad hmac"
        else:
            assert struct.pack(">I", zlib.crc32(head + payload) & 0xFFFFFFFF) == chk, "bad crc"
        if self.v34:
            plain = unpad(aes(key, payload, False)) if payload else b""
            if plain.startswith(self.ver):
                plain = plain[15:]
        else:
            if payload.startswith(self.ver):
                payload = payload[15:]
            plain = unpad(aes(key, payload, False)) if payload else b""
        return cmd, plain

    # ---- session -------------------------------------------------------
    def serve(self, conn):
        key = self.local_key
        local_nonce = None
        remote_nonce = None
        while True:
            try:
                cmd, plain = self.unpack(conn, key)
            except EOFError:
                return
            print("mock: cmd=0x%02x plain=%r" % (cmd, plain), flush=True)
            if cmd == 3:  # session key negotiation start
                local_nonce = plain[:16]
                remote_nonce = os.urandom(16)
                resp = remote_nonce + hmac.new(self.local_key, local_nonce, hashlib.sha256).digest()
                conn.sendall(self.pack(4, resp, self.local_key))
            elif cmd == 5:
                assert plain[:32] == hmac.new(self.local_key, remote_nonce, hashlib.sha256).digest(), "bad finish"
                mix = bytes(a ^ b for a, b in zip(local_nonce, remote_nonce))
                key = aes(self.local_key, mix, True)
            elif cmd in (7, 0x0D):
                req = json.loads(plain)
                dps = req["data"]["dps"] if "data" in req else req["dps"]
                self.dps.update(dps)
                if not os.environ.get("TUYA_MOCK_NOACK"):
                    conn.sendall(self.pack(cmd, b"", key))  # ack with an empty payload
                if self.v34:
                    st = {"protocol": 4, "t": int(time.time()), "data": {"dps": dps}}
                    conn.sendall(self.pack(8, json.dumps(st, separators=(",", ":")).encode(), key, True))
                else:
                    st = {"devId": self.dev_id, "dps": dps, "t": int(time.time())}
                    conn.sendall(self.pack(8, json.dumps(st, separators=(",", ":")).encode(), key, True))
            elif cmd in (0x0A, 0x10):
                st = {"dps": self.dps}
                if not self.v34:
                    st = {"devId": self.dev_id, "dps": self.dps}
                conn.sendall(self.pack(cmd, json.dumps(st, separators=(",", ":")).encode(), key))
            elif cmd == 9:
                conn.sendall(self.pack(9, b"", key))
            else:
                print("mock: unknown command", cmd, flush=True)


def main():
    port, version, dev_id, key = int(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4].encode()
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(1)
    print("mock: listening", port, version, flush=True)
    dev = Device(version, dev_id, key)
    while True:
        conn, _ = srv.accept()
        try:
            dev.serve(conn)
        except Exception as e:  # keep serving after a failed test
            print("mock: error:", repr(e), flush=True)
        finally:
            conn.close()


if __name__ == "__main__":
    main()
