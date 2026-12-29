#!/usr/bin/env python3
# @file    wgpeer.py
#
# @author  Daniel Zorychta
#
# @brief   WireGuard client for tests (tools/simtest.py). It is an independent
#          implementation of the protocol (initiator side), only the Python
#          standard library is used. Incorrect messages can be created too.
#          Not for real use: calculations are slow and not constant-time.
#
#          Usage: tools/wgpeer.py      check of cryptography (RFC test vectors)
#
#          MIT License
#
#          Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>
#
#          Permission is hereby granted, free of charge, to any person obtaining
#          a copy of this software and associated documentation files (the
#          "Software"), to deal in the Software without restriction, including
#          without limitation the rights to use, copy, modify, merge, publish,
#          distribute, sublicense, and/or sell copies of the Software, and to
#          permit persons to whom the Software is furnished to do so, subject to
#          the following conditions:
#
#          The above copyright notice and this permission notice shall be included
#          in all copies or substantial portions of the Software.
#
#          THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
#          OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
#          MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
#          IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
#          CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
#          TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
#          SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

import base64
import hashlib
import hmac
import os
import socket
import struct
import sys
import time

P = 2**255 - 19

CONSTRUCTION = b"Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s"
IDENTIFIER = b"WireGuard v1 zx2c4 Jason@zx2c4.com"
LABEL_MAC1 = b"mac1----"
LABEL_COOKIE = b"cookie--"

MSG_INITIATION, MSG_RESPONSE, MSG_COOKIE, MSG_DATA = 1, 2, 3, 4


# --------------------------------------------------------------------------------------------------
# cryptography
# --------------------------------------------------------------------------------------------------
def x25519(private, public):
    """X25519 (RFC 7748)"""
    k = bytearray(private)
    k[0] &= 248
    k[31] = (k[31] & 127) | 64
    k = int.from_bytes(k, "little")
    x1 = (int.from_bytes(public, "little") & (2**255 - 1)) % P
    x2, z2, x3, z3, swap = 1, 0, x1, 1, 0

    for t in range(254, -1, -1):
        bit = (k >> t) & 1
        if swap ^ bit:
            x2, x3, z2, z3 = x3, x2, z3, z2
        swap = bit
        a, b = x2 + z2, x2 - z2
        aa, bb = a * a % P, b * b % P
        e = aa - bb
        da, cb = (x3 - z3) * a % P, (x3 + z3) * b % P
        x3, z3 = (da + cb) ** 2 % P, x1 * (da - cb) ** 2 % P
        x2, z2 = aa * bb % P, e * (aa + 121665 * e) % P

    if swap:
        x2, z2 = x3, z3
    return (x2 * pow(z2, P - 2, P) % P).to_bytes(32, "little")


def public_key(private):
    return x25519(private, b"\x09" + bytes(31))


def chacha_rounds(state):
    x = list(state)

    def quarter(a, b, c, d):
        for (p, q, r, n) in ((a, b, d, 16), (c, d, b, 12), (a, b, d, 8), (c, d, b, 7)):
            x[p] = (x[p] + x[q]) & 0xFFFFFFFF
            v = x[r] ^ x[p]
            x[r] = ((v << n) | (v >> (32 - n))) & 0xFFFFFFFF

    for _ in range(10):
        quarter(0, 4, 8, 12)
        quarter(1, 5, 9, 13)
        quarter(2, 6, 10, 14)
        quarter(3, 7, 11, 15)
        quarter(0, 5, 10, 15)
        quarter(1, 6, 11, 12)
        quarter(2, 7, 8, 13)
        quarter(3, 4, 9, 14)
    return x


SIGMA = struct.unpack("<4I", b"expand 32-byte k")


def chacha20(key, nonce, data, counter):
    """ChaCha20 (RFC 8439), nonce: 12 bytes"""
    out = bytearray()
    for i in range(0, len(data), 64):
        state = SIGMA + struct.unpack("<8I", key) + (counter + i // 64,) + struct.unpack("<3I", nonce)
        block = struct.pack("<16I", *((a + b) & 0xFFFFFFFF for a, b in zip(chacha_rounds(state), state)))
        out += bytes(a ^ b for a, b in zip(data[i : i + 64], block))
    return bytes(out)


def poly1305(key, data):
    r = int.from_bytes(key[:16], "little") & 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF
    a = 0
    for i in range(0, len(data), 16):
        a = (a + int.from_bytes(data[i : i + 16] + b"\x01", "little")) * r % (2**130 - 5)
    return ((a + int.from_bytes(key[16:], "little")) & (2**128 - 1)).to_bytes(16, "little")


def aead_tag(key, nonce, cipher, ad):
    def pad(b):
        return b + bytes(-len(b) % 16)

    return poly1305(
        chacha20(key, nonce, bytes(32), 0), pad(ad) + pad(cipher) + struct.pack("<QQ", len(ad), len(cipher))
    )


def aead_encrypt(key, counter, plain, ad=b"", nonce=None):
    nonce = nonce or struct.pack("<IQ", 0, counter)
    cipher = chacha20(key, nonce, plain, 1)
    return cipher + aead_tag(key, nonce, cipher, ad)


def aead_decrypt(key, counter, data, ad=b"", nonce=None):
    """returns None if authentication fails"""
    nonce = nonce or struct.pack("<IQ", 0, counter)
    if len(data) < 16 or not hmac.compare_digest(aead_tag(key, nonce, data[:-16], ad), data[-16:]):
        return None
    return chacha20(key, nonce, data[:-16], 1)


def xaead_decrypt(key, nonce, data, ad):
    """XChaCha20-Poly1305 (cookie), nonce: 24 bytes"""
    x = chacha_rounds(SIGMA + struct.unpack("<8I", key) + struct.unpack("<4I", nonce[:16]))
    return aead_decrypt(struct.pack("<8I", *(x[:4] + x[12:])), 0, data, ad, bytes(4) + nonce[16:])


def blake2s(*data):
    return hashlib.blake2s(b"".join(data)).digest()


def mac(key, data):
    return hashlib.blake2s(data, key=key, digest_size=16).digest()


def kdf(key, data, n):
    t0 = hmac.new(key, data, hashlib.blake2s).digest()
    out = []
    t = b""
    for i in range(1, n + 1):
        t = hmac.new(t0, t + bytes([i]), hashlib.blake2s).digest()
        out.append(t)
    return out


# --------------------------------------------------------------------------------------------------
# client
# --------------------------------------------------------------------------------------------------
class Client:
    def __init__(self, server, port, server_public, private=None, psk=bytes(32)):
        self.server = (server, port)
        self.server_public = server_public
        self.private = private or os.urandom(32)
        self.public = public_key(self.private)
        self.psk = psk
        self.cookie = None
        self.initiation_time = 0
        self.session = None
        self.sock = None
        self.new_socket()

    def new_socket(self):
        """new source port: roaming"""
        if self.sock:
            self.sock.close()
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("", 0))

    def send(self, data):
        self.sock.sendto(data, self.server)

    def receive(self, timeout=1.0):
        """returns datagram or None"""
        self.sock.settimeout(max(timeout, 0.001))
        try:
            return self.sock.recv(2048)
        except (socket.timeout, ConnectionError):
            return None

    def drain(self):
        while self.receive(0.05):
            pass

    def create_initiation(self, timestamp=None):
        """creates message, state of handshake is saved in self.hs"""
        t = timestamp or time.time()
        tai64n = struct.pack(">QI", 0x400000000000000A + int(t), int((t % 1) * 1e9))
        eph = os.urandom(32)
        eph_pub = public_key(eph)
        c = blake2s(CONSTRUCTION)
        h = blake2s(c, IDENTIFIER)
        h = blake2s(h, self.server_public)
        c = kdf(c, eph_pub, 1)[0]
        h = blake2s(h, eph_pub)
        c, k = kdf(c, x25519(eph, self.server_public), 2)
        static = aead_encrypt(k, 0, self.public, h)
        h = blake2s(h, static)
        c, k = kdf(c, x25519(self.private, self.server_public), 2)
        stamp = aead_encrypt(k, 0, tai64n, h)
        h = blake2s(h, stamp)

        index = int.from_bytes(os.urandom(4), "little")
        msg = struct.pack("<II", MSG_INITIATION, index) + eph_pub + static + stamp
        mac1 = mac(blake2s(LABEL_MAC1, self.server_public), msg)
        msg += mac1
        msg += mac(self.cookie, msg) if self.cookie else bytes(16)
        self.hs = (index, eph, c, h, mac1)
        return msg

    def process_cookie(self, msg):
        kind, index = struct.unpack("<II", msg[:8])
        if kind != MSG_COOKIE or len(msg) != 64 or index != self.hs[0]:
            return False
        self.cookie = xaead_decrypt(blake2s(LABEL_COOKIE, self.server_public), msg[8:32], msg[32:], self.hs[4])
        return self.cookie is not None

    def process_response(self, msg):
        """returns new session or None"""
        if not msg or len(msg) != 92 or msg[:4] != struct.pack("<I", MSG_RESPONSE):
            return None
        index, eph, c, h, _ = self.hs
        remote, receiver = struct.unpack("<II", msg[4:12])
        if receiver != index or mac(blake2s(LABEL_MAC1, self.public), msg[:60]) != msg[60:76]:
            return None
        e = msg[12:44]
        c = kdf(c, e, 1)[0]
        h = blake2s(h, e)
        c = kdf(c, x25519(eph, e), 1)[0]
        c = kdf(c, x25519(self.private, e), 1)[0]
        c, t, k = kdf(c, self.psk, 3)
        h = blake2s(h, t)
        if aead_decrypt(k, 0, msg[44:60], h) != b"":
            return None
        tx, rx = kdf(c, b"", 2)
        return {"local": index, "remote": remote, "tx": tx, "rx": rx, "counter": 0}

    def handshake(self, timeout=2.0):
        """returns True on success, session is saved in self.session"""
        time.sleep(max(0, self.initiation_time + 0.6 - time.time()))  # limit of server: 2 per second
        self.initiation_time = time.time()
        self.send(self.create_initiation())
        end = time.time() + timeout
        while time.time() < end:
            session = self.process_response(self.receive(end - time.time()))
            if session:
                self.session = session
                return True
        return False

    def create_data(self, plain, session=None, counter=None):
        s = session or self.session
        if counter is None:
            counter = s["counter"]
            s["counter"] += 1
        plain += bytes(-len(plain) % 16)
        return struct.pack("<IIQ", MSG_DATA, s["remote"], counter) + aead_encrypt(s["tx"], counter, plain)

    def receive_data(self, timeout=1.0, session=None):
        """returns IP packet (b"": keepalive) or None"""
        s = session or self.session
        end = time.time() + timeout
        while time.time() < end:
            msg = self.receive(end - time.time())
            if msg and len(msg) >= 32 and msg[:4] == struct.pack("<I", MSG_DATA):
                receiver, counter = struct.unpack("<IQ", msg[4:16])
                if receiver == s["local"]:
                    return aead_decrypt(s["rx"], counter, msg[16:])
        return None


# --------------------------------------------------------------------------------------------------
# IP packets
# --------------------------------------------------------------------------------------------------
def checksum(data):
    data += bytes(len(data) % 2)
    s = sum(struct.unpack(">%uH" % (len(data) // 2), data))
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    return ~s & 0xFFFF


def ip_packet(src, dst, proto, payload):
    hdr = struct.pack(
        ">BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), 0, 0, 64, proto, 0, socket.inet_aton(src), socket.inet_aton(dst)
    )
    return hdr[:10] + struct.pack(">H", checksum(hdr)) + hdr[12:] + payload


def ping(src, dst, seq=1, size=56):
    data = bytes(i & 0xFF for i in range(size))
    icmp = struct.pack(">BBHHH", 8, 0, 0, 0x1234, seq) + data
    return ip_packet(src, dst, 1, icmp[:2] + struct.pack(">H", checksum(icmp)) + icmp[4:])


def is_pong(packet, src, dst, seq=1, size=56):
    """packet: answer to ping(src, dst, seq, size)"""
    if not packet or len(packet) < 28 + size:
        return False
    packet = packet[: 28 + size]
    return (
        struct.unpack(">H", packet[2:4])[0] == len(packet)
        and packet[9] == 1
        and packet[12:20] == socket.inet_aton(dst) + socket.inet_aton(src)
        and checksum(packet[:20]) == 0
        and packet[20] == 0
        and checksum(packet[20:]) == 0
        and struct.unpack(">H", packet[26:28])[0] == seq
        and packet[28:] == bytes(i & 0xFF for i in range(size))
    )


def b64(key):
    return base64.b64encode(key).decode()


def self_test():
    """test vectors: RFC 7748 (5.2), RFC 8439 (2.8.2)"""
    h = bytes.fromhex
    k = h("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4")
    u = h("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c")
    assert x25519(k, u) == h("c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552")
    k = u = b"\x09" + bytes(31)
    for i in range(1000):
        k, u = x25519(k, u), k
        if i == 0:
            assert k == h("422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079")
    assert k == h("684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51")
    text = (
        b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, "
        b"sunscreen would be it."
    )
    key, nonce = bytes(range(0x80, 0xA0)), h("070000004041424344454647")
    ad = h("50515253c0c1c2c3c4c5c6c7")
    data = aead_encrypt(key, 0, text, ad, nonce)
    assert data[-16:] == h("1ae10b594f09e26a7e902ecbd0600691")
    assert aead_decrypt(key, 0, data, ad, nonce) == text


if __name__ == "__main__":
    self_test()
    print("OK")
    sys.exit(0)
