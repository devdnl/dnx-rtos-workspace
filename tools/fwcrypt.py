#!/usr/bin/env python3
# @file    fwcrypt.py
#
# @brief   Encrypted and signed firmware files (any input file) for the fwcrypt library of dnx RTOS
#          (packages/dnx/libs/fwcrypt, verification and decryption on the device by /dev/crypto).
#
#          Payload is encrypted by AES-256-CTR (random initial counter block), then header and cipher
#          text are signed by Ed25519 (encrypt-then-sign, signature of SHA-256 of the signed part).
#          Documentation (keys, PC and device usage): tools/fwcrypt.md, format: packages/dnx/libs/fwcrypt/fwcrypt.h.
#
#          Commands:
#            genkey   generate AES-256 key (32 random bytes) and Ed25519 key pair (PEM)
#            pack     encrypt and sign file
#            verify   verify signature (and decrypt with --aes-key and -o)
#            info     print header of file
#            export   keys for the device: raw binary files (fwcrypt program) or C header
#
#          Crypto backend: Python module "cryptography" when installed, otherwise the openssl
#          program (OpenSSL 1.1.1 or newer). Select by --backend. Note: openssl backend passes the
#          AES key to "openssl enc -K" on the command line (visible in the process list of the
#          build machine).
#
#          Key files:
#            AES key       32 bytes binary or 64 hexadecimal digits (text)
#            signing key   Ed25519 private key PEM (openssl genpkey -algorithm ed25519), can be
#                          encrypted (--passin of openssl, password prompt of cryptography backend)
#            public key    PEM or DER (openssl pkey -pubout) or 32 bytes binary
#
#          Example:
#            tools/fwcrypt.py genkey --aes-key keys/fw.aes --sign-key keys/fw-sign.pem --pub-key keys/fw-sign.pub
#            tools/fwcrypt.py pack -i build/example/example_app.bin -o fw.dfw --aes-key keys/fw.aes \
#                                  --sign-key keys/fw-sign.pem --fw-version 0x00030c00
#            tools/fwcrypt.py verify -i fw.dfw --pub-key keys/fw-sign.pub
#            tools/fwcrypt.py export --aes-key keys/fw.aes --pub-key keys/fw-sign.pub --c-header fwkeys.h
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

import argparse
import base64
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile

MAGIC = b"DNXFWENC"
FORMAT_VERSION = 1
HEADER_SIZE = 64
SIGNATURE_SIZE = 64
AES_KEY_SIZE = 32
PUBLIC_KEY_SIZE = 32
IV_SIZE = 16
KEY_ID_SIZE = 8
CIPHER_AES_256_CTR = 1
SIGNATURE_ED25519_SHA256 = 1
MAX_PAYLOAD_SIZE = 0x7FFFFFFF - HEADER_SIZE - SIGNATURE_SIZE

# header: magic, format, header size, cipher, signature, reserved, size, fw version, flags, iv,
# AES key ID, signing key ID
HEADER = struct.Struct("<8sHHBBHQII16s8s8s")
assert HEADER.size == HEADER_SIZE

# SubjectPublicKeyInfo of Ed25519 (RFC 8410) without the 32 bytes of key
ED25519_SPKI_PREFIX = bytes.fromhex("302a300506032b6570032100")


class FwError(Exception):
    pass


# ------------------------------------------------------------------------------------------------
# key files
# ------------------------------------------------------------------------------------------------
def read_file(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError as e:
        raise FwError("%s: %s" % (path, e.strerror))


def write_file(path, data, mode=0o644, force=True):
    if not force and os.path.exists(path):
        raise FwError("%s: file exists (use --force)" % path)
    d = os.path.dirname(path)
    if d:
        os.makedirs(d, exist_ok=True)
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, mode)
    with os.fdopen(fd, "wb") as f:
        f.write(data)
    os.chmod(path, mode)


def load_aes_key(path):
    data = read_file(path)
    if len(data) == AES_KEY_SIZE:
        return data
    try:
        key = bytes.fromhex(data.decode("ascii").strip())
    except (UnicodeDecodeError, ValueError):
        key = b""
    if len(key) != AES_KEY_SIZE:
        raise FwError("%s: AES key must have 32 bytes (binary) or 64 hexadecimal digits" % path)
    return key


def pem_body(data, label):
    text = data.decode("ascii", "replace")
    begin, end = "-----BEGIN %s-----" % label, "-----END %s-----" % label
    if begin not in text or end not in text:
        return None
    body = text.split(begin, 1)[1].split(end, 1)[0]
    return base64.b64decode("".join(body.split()))


def load_public_key(path):
    data = read_file(path)
    if len(data) == PUBLIC_KEY_SIZE:
        return data
    der = pem_body(data, "PUBLIC KEY") if data.lstrip().startswith(b"-----") else data
    if der is None or len(der) != len(ED25519_SPKI_PREFIX) + PUBLIC_KEY_SIZE or \
            not der.startswith(ED25519_SPKI_PREFIX):
        raise FwError("%s: not an Ed25519 public key (PEM, DER or 32 bytes)" % path)
    return der[len(ED25519_SPKI_PREFIX):]


def public_key_pem(raw):
    b64 = base64.b64encode(ED25519_SPKI_PREFIX + raw).decode()
    return ("-----BEGIN PUBLIC KEY-----\n%s\n-----END PUBLIC KEY-----\n" % b64).encode()


def key_id(key):
    return hashlib.sha256(key).digest()[:KEY_ID_SIZE]


# ------------------------------------------------------------------------------------------------
# backends
# ------------------------------------------------------------------------------------------------
class PythonBackend:
    name = "cryptography"

    def __init__(self, passin=None):
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
        from cryptography.hazmat.primitives.asymmetric import ed25519
        from cryptography.hazmat.primitives import serialization
        self.Cipher, self.algorithms, self.modes = Cipher, algorithms, modes
        self.ed25519, self.serialization = ed25519, serialization
        self.passin = passin

    def aes_ctr(self, key, iv, data):
        c = self.Cipher(self.algorithms.AES(key), self.modes.CTR(iv)).encryptor()
        return c.update(data) + c.finalize()

    def _private_key(self, path):
        data = read_file(path)
        password = None
        while True:
            try:
                key = self.serialization.load_pem_private_key(data, password)
                break
            except TypeError:  # encrypted key, no password
                password = self._password(path)
            except ValueError as e:
                raise FwError("%s: %s" % (path, e))
        if not isinstance(key, self.ed25519.Ed25519PrivateKey):
            raise FwError("%s: not an Ed25519 private key" % path)
        return key

    def _password(self, path):
        if self.passin and self.passin.startswith("pass:"):
            return self.passin[5:].encode()
        if self.passin and self.passin.startswith("env:"):
            return os.environ.get(self.passin[4:], "").encode()
        if self.passin and self.passin.startswith("file:"):
            return read_file(self.passin[5:]).splitlines()[0]
        import getpass
        return getpass.getpass("Password of %s: " % path).encode()

    def sign(self, key_path, msg):
        return self._private_key(key_path).sign(msg)

    def public_from_private(self, key_path):
        pub = self._private_key(key_path).public_key()
        return pub.public_bytes(self.serialization.Encoding.Raw, self.serialization.PublicFormat.Raw)

    def verify(self, pub, msg, sig):
        try:
            self.ed25519.Ed25519PublicKey.from_public_bytes(pub).verify(sig, msg)
            return True
        except Exception:
            return False

    def generate_sign_key(self):
        key = self.ed25519.Ed25519PrivateKey.generate()
        return key.private_bytes(self.serialization.Encoding.PEM, self.serialization.PrivateFormat.PKCS8,
                                 self.serialization.NoEncryption())


class OpensslBackend:
    name = "openssl"

    def __init__(self, passin=None):
        self.openssl = shutil.which("openssl")
        if not self.openssl:
            raise FwError("openssl program not found (install OpenSSL or Python module cryptography)")
        self.passin = passin

    def _run(self, args, data=None):
        p = subprocess.run([self.openssl] + args, input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if p.returncode != 0:
            raise FwError("openssl %s: %s" % (args[0], p.stderr.decode(errors="replace").strip()))
        return p.stdout

    def _pass(self):
        return ["-passin", self.passin] if self.passin else []

    def aes_ctr(self, key, iv, data):
        return self._run(["enc", "-aes-256-ctr", "-nosalt", "-K", key.hex(), "-iv", iv.hex()], data)

    def sign(self, key_path, msg):
        with tempfile.TemporaryDirectory() as tmp:
            m = os.path.join(tmp, "msg")
            write_file(m, msg)
            sig = self._run(["pkeyutl", "-sign", "-inkey", key_path, "-rawin", "-in", m] + self._pass())
        if len(sig) != SIGNATURE_SIZE:
            raise FwError("%s: not an Ed25519 private key" % key_path)
        return sig

    def public_from_private(self, key_path):
        der = self._run(["pkey", "-in", key_path, "-pubout", "-outform", "DER"] + self._pass())
        if len(der) != len(ED25519_SPKI_PREFIX) + PUBLIC_KEY_SIZE or not der.startswith(ED25519_SPKI_PREFIX):
            raise FwError("%s: not an Ed25519 private key" % key_path)
        return der[len(ED25519_SPKI_PREFIX):]

    def verify(self, pub, msg, sig):
        with tempfile.TemporaryDirectory() as tmp:
            k, m, s = (os.path.join(tmp, n) for n in ("pub.pem", "msg", "sig"))
            write_file(k, public_key_pem(pub))
            write_file(m, msg)
            write_file(s, sig)
            p = subprocess.run([self.openssl, "pkeyutl", "-verify", "-pubin", "-inkey", k, "-rawin", "-in", m,
                                "-sigfile", s], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            return p.returncode == 0

    def generate_sign_key(self):
        return self._run(["genpkey", "-algorithm", "ed25519"])


def backend(args):
    choice = getattr(args, "backend", "auto")
    passin = getattr(args, "passin", None)
    if choice in ("auto", "python"):
        try:
            return PythonBackend(passin)
        except ImportError:
            if choice == "python":
                raise FwError("Python module cryptography is not installed")
    return OpensslBackend(passin)


# ------------------------------------------------------------------------------------------------
# file format
# ------------------------------------------------------------------------------------------------
def parse_header(data):
    if len(data) < HEADER_SIZE:
        raise FwError("file too short")
    (magic, fmt, hsize, cipher, sign, _, size, fw_version, flags, iv, aes_id, sign_id) = \
        HEADER.unpack_from(data)
    if magic != MAGIC:
        raise FwError("not a firmware file (magic)")
    if fmt != FORMAT_VERSION or hsize != HEADER_SIZE:
        raise FwError("unsupported format %u (header %u bytes)" % (fmt, hsize))
    if cipher != CIPHER_AES_256_CTR or sign != SIGNATURE_ED25519_SHA256:
        raise FwError("unsupported cipher %u or signature %u" % (cipher, sign))
    if size > MAX_PAYLOAD_SIZE or len(data) < HEADER_SIZE + size + SIGNATURE_SIZE:
        raise FwError("file too short (payload %u bytes)" % size)
    return dict(size=size, fw_version=fw_version, flags=flags, iv=iv, aes_key_id=aes_id, sign_key_id=sign_id)


def pack(be, plain, aes_key, sign_key_path, fw_version, flags, iv=None):
    if len(plain) > MAX_PAYLOAD_SIZE:
        raise FwError("input file too big")
    pub = be.public_from_private(sign_key_path)
    iv = iv if iv is not None else os.urandom(IV_SIZE)
    if len(iv) != IV_SIZE:
        raise FwError("initial counter block must have 16 bytes")
    header = HEADER.pack(MAGIC, FORMAT_VERSION, HEADER_SIZE, CIPHER_AES_256_CTR, SIGNATURE_ED25519_SHA256, 0,
                         len(plain), fw_version, flags, iv, key_id(aes_key), key_id(pub))
    signed = header + be.aes_ctr(aes_key, iv, plain)
    sig = be.sign(sign_key_path, hashlib.sha256(signed).digest())
    if not be.verify(pub, hashlib.sha256(signed).digest(), sig):
        raise FwError("signature check failed")
    return signed + sig


def verify(be, data, pub):
    info = parse_header(data)
    if info["sign_key_id"] != key_id(pub):
        raise FwError("signed by other key (key ID %s)" % info["sign_key_id"].hex())
    end = HEADER_SIZE + info["size"]
    if not be.verify(pub, hashlib.sha256(data[:end]).digest(), data[end:end + SIGNATURE_SIZE]):
        raise FwError("signature not valid")
    return info


def decrypt(be, data, info, aes_key):
    if info["aes_key_id"] != key_id(aes_key):
        raise FwError("encrypted by other AES key (key ID %s)" % info["aes_key_id"].hex())
    return be.aes_ctr(aes_key, info["iv"], data[HEADER_SIZE:HEADER_SIZE + info["size"]])


# ------------------------------------------------------------------------------------------------
# commands
# ------------------------------------------------------------------------------------------------
def public_key_arg(be, args):
    if args.pub_key:
        return load_public_key(args.pub_key)
    if args.sign_key:
        return be.public_from_private(args.sign_key)
    raise FwError("--pub-key or --sign-key is required")


def cmd_genkey(args):
    be = backend(args)
    for path in (args.aes_key, args.sign_key, args.pub_key):
        if path and os.path.exists(path) and not args.force:
            raise FwError("%s: file exists (use --force)" % path)
    if args.aes_key:
        write_file(args.aes_key, os.urandom(AES_KEY_SIZE), 0o600)
        print("AES key:      %s (ID %s)" % (args.aes_key, key_id(load_aes_key(args.aes_key)).hex()))
    if args.sign_key:
        write_file(args.sign_key, be.generate_sign_key(), 0o600)
        pub = be.public_from_private(args.sign_key)
        print("signing key:  %s (ID %s)" % (args.sign_key, key_id(pub).hex()))
        if args.pub_key:
            write_file(args.pub_key, public_key_pem(pub))
            print("public key:   %s" % args.pub_key)
    elif args.pub_key:
        raise FwError("--pub-key needs --sign-key")
    if not args.aes_key and not args.sign_key:
        raise FwError("nothing to generate (--aes-key, --sign-key)")


def cmd_pack(args):
    be = backend(args)
    iv = bytes.fromhex(args.iv) if args.iv else None
    out = pack(be, read_file(args.input), load_aes_key(args.aes_key), args.sign_key, args.fw_version, args.flags, iv)
    write_file(args.output, out)
    info = parse_header(out)
    print("%s: %u bytes, payload %u bytes, fw version 0x%08x, AES key ID %s, signing key ID %s (%s)"
          % (args.output, len(out), info["size"], info["fw_version"], info["aes_key_id"].hex(),
             info["sign_key_id"].hex(), be.name))


def cmd_verify(args):
    be = backend(args)
    data = read_file(args.input)
    info = verify(be, data, public_key_arg(be, args))
    if args.output:
        if not args.aes_key:
            raise FwError("-o needs --aes-key")
        write_file(args.output, decrypt(be, data, info, load_aes_key(args.aes_key)))
        print("%s: OK, decrypted to %s" % (args.input, args.output))
    else:
        print("%s: OK" % args.input)


def cmd_info(args):
    info = parse_header(read_file(args.input))
    print("format       %u" % FORMAT_VERSION)
    print("cipher       AES-256-CTR")
    print("signature    Ed25519 (SHA-256)")
    print("size         %u" % info["size"])
    print("fw version   0x%08x" % info["fw_version"])
    print("flags        0x%08x" % info["flags"])
    print("iv           %s" % info["iv"].hex())
    print("aes key id   %s" % info["aes_key_id"].hex())
    print("sign key id  %s" % info["sign_key_id"].hex())


def c_array(name, data):
    rows = ["        " + " ".join("0x%02x," % b for b in data[i:i + 16]) for i in range(0, len(data), 16)]
    return "static const uint8_t %s[%u] = {\n%s\n};\n" % (name, len(data), "\n".join(rows))


def cmd_export(args):
    be = backend(args)
    aes = load_aes_key(args.aes_key) if args.aes_key else None
    pub = public_key_arg(be, args) if (args.pub_key or args.sign_key) else None
    if not aes and not pub:
        raise FwError("nothing to export (--aes-key, --pub-key, --sign-key)")
    if args.aes_bin:
        if not aes:
            raise FwError("--aes-bin needs --aes-key")
        write_file(args.aes_bin, aes, 0o600)
    if args.pub_bin:
        if not pub:
            raise FwError("--pub-bin needs --pub-key or --sign-key")
        write_file(args.pub_bin, pub)
    if args.c_header:
        guard = "_" + "".join(c if c.isalnum() else "_" for c in os.path.basename(args.c_header).upper()) + "_"
        text = "/* Keys of fwcrypt library, generated by tools/fwcrypt.py. */\n\n"
        text += "#ifndef %s\n#define %s\n\n#include <stdint.h>\n\n" % (guard, guard)
        if aes:
            text += "/* AES key ID %s - keep secret */\n" % key_id(aes).hex() + c_array(args.c_name + "_AES_KEY", aes)
            text += "\n"
        if pub:
            text += "/* public key ID %s */\n" % key_id(pub).hex() + c_array(args.c_name + "_PUBLIC_KEY", pub)
            text += "\n"
        text += "#endif /* %s */\n" % guard
        write_file(args.c_header, text.encode(), 0o600 if aes else 0o644)
    if not (args.aes_bin or args.pub_bin or args.c_header):
        if aes:
            print("aes key id   %s" % key_id(aes).hex())
        if pub:
            print("public key   %s" % pub.hex())
            print("sign key id  %s" % key_id(pub).hex())


def main():
    p = argparse.ArgumentParser(description="Encrypted and signed firmware files of dnx RTOS (fwcrypt).")
    p.add_argument("--backend", choices=("auto", "python", "openssl"), default="auto",
                   help="crypto backend (default: cryptography module, otherwise openssl program)")
    p.add_argument("--passin", help="password of encrypted signing key (openssl syntax: pass:, env:, file:)")
    sub = p.add_subparsers(dest="cmd", required=True)

    s = sub.add_parser("genkey", help="generate AES key and Ed25519 key pair")
    s.add_argument("--aes-key", help="output: AES-256 key (32 bytes binary)")
    s.add_argument("--sign-key", help="output: Ed25519 private key (PEM)")
    s.add_argument("--pub-key", help="output: Ed25519 public key (PEM)")
    s.add_argument("--force", action="store_true", help="overwrite existing files")
    s.set_defaults(func=cmd_genkey)

    s = sub.add_parser("pack", help="encrypt and sign file")
    s.add_argument("-i", "--input", required=True, help="input file (any)")
    s.add_argument("-o", "--output", required=True, help="output file")
    s.add_argument("--aes-key", required=True, help="AES-256 key file")
    s.add_argument("--sign-key", required=True, help="Ed25519 private key (PEM)")
    s.add_argument("--fw-version", type=lambda v: int(v, 0), default=0, help="firmware version (32-bit)")
    s.add_argument("--flags", type=lambda v: int(v, 0), default=0, help="flags (32-bit, user value)")
    s.add_argument("--iv", help=argparse.SUPPRESS)  # tests only: initial counter block (hex), never reuse
    s.set_defaults(func=cmd_pack)

    s = sub.add_parser("verify", help="verify signature, optionally decrypt")
    s.add_argument("-i", "--input", required=True, help="encrypted file")
    s.add_argument("--pub-key", help="Ed25519 public key (PEM, DER or 32 bytes)")
    s.add_argument("--sign-key", help="Ed25519 private key (public key is derived)")
    s.add_argument("--aes-key", help="AES-256 key file (decryption)")
    s.add_argument("-o", "--output", help="decrypted file")
    s.set_defaults(func=cmd_verify)

    s = sub.add_parser("info", help="print header of file")
    s.add_argument("-i", "--input", required=True, help="encrypted file")
    s.set_defaults(func=cmd_info)

    s = sub.add_parser("export", help="export keys for the device")
    s.add_argument("--aes-key", help="AES-256 key file")
    s.add_argument("--pub-key", help="Ed25519 public key (PEM, DER or 32 bytes)")
    s.add_argument("--sign-key", help="Ed25519 private key (public key is derived)")
    s.add_argument("--aes-bin", help="output: AES key, 32 bytes binary")
    s.add_argument("--pub-bin", help="output: public key, 32 bytes binary")
    s.add_argument("--c-header", help="output: C header with key arrays")
    s.add_argument("--c-name", default="FWCRYPT", help="prefix of C arrays (default FWCRYPT)")
    s.set_defaults(func=cmd_export)

    args = p.parse_args()
    for n in ("fw_version", "flags"):
        if not 0 <= getattr(args, n, 0) <= 0xFFFFFFFF:
            p.error("--%s must be a 32-bit value" % n.replace("_", "-"))
    try:
        args.func(args)
    except FwError as e:
        print("fwcrypt: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
