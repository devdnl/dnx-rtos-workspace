#!/usr/bin/env python3
# @file    luks1.py
#
# @brief   LUKS1 volumes on the host for tests of the CRYPT driver (tools/simtest.py): volumes are
#          formatted and checked by libcryptsetup (library of Linux cryptsetup, package
#          cryptsetup/libcryptsetup12), data are encrypted and decrypted by libcrypto (OpenSSL).
#          Both libraries are used by ctypes; available() returns the reason when one is missing.
#
#          Volume (file) functions:
#            fmt(path, passphrase, cipher, mode, key_bytes, hash, iterations)  format (key slot 0)
#            add_key(path, passphrase, new_passphrase, slot)                    add key slot
#            check_key(path, passphrase)       key slot opened by passphrase (None: wrong passphrase)
#            volume_key(path, passphrase)      volume key
#            info(path)                         cipher, mode, hash, key size, data offset [sectors]
#            write_data(path, passphrase, data) encrypt data to the beginning of data area
#            read_data(path, passphrase, size)  decrypt data area (size: None - whole area)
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

import ctypes
import ctypes.util
import hashlib
import struct

SECTOR_SIZE = 512
CRYPT_ANY_SLOT = -1
CRYPT_PBKDF_NO_BENCHMARK = 1 << 1


class _Params(ctypes.Structure):  # struct crypt_params_luks1
    _fields_ = [("hash", ctypes.c_char_p), ("data_alignment", ctypes.c_size_t), ("data_device", ctypes.c_char_p)]


class _Pbkdf(ctypes.Structure):  # struct crypt_pbkdf_type
    _fields_ = [("type", ctypes.c_char_p), ("hash", ctypes.c_char_p), ("time_ms", ctypes.c_uint32),
                ("iterations", ctypes.c_uint32), ("max_memory_kb", ctypes.c_uint32),
                ("parallel_threads", ctypes.c_uint32), ("flags", ctypes.c_uint32)]


def _load(names):
    for name in names:
        try:
            return ctypes.CDLL(name)
        except OSError:
            pass
    return None


_cs = _load(["libcryptsetup.so.12", ctypes.util.find_library("cryptsetup") or "libcryptsetup.so"])
_ssl = _load(["libcrypto.so.3", ctypes.util.find_library("crypto") or "libcrypto.so", "libcrypto.so.1.1"])

if _cs:
    _cs.crypt_init.argtypes = [ctypes.POINTER(ctypes.c_void_p), ctypes.c_char_p]
    _cs.crypt_free.argtypes = [ctypes.c_void_p]
    _cs.crypt_load.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p]
    _cs.crypt_set_pbkdf_type.argtypes = [ctypes.c_void_p, ctypes.POINTER(_Pbkdf)]
    _cs.crypt_format.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p,
                                 ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p]
    _cs.crypt_keyslot_add_by_volume_key.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p,
                                                    ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    _cs.crypt_keyslot_add_by_passphrase.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p,
                                                    ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    _cs.crypt_activate_by_passphrase.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int,
                                                 ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint32]
    _cs.crypt_volume_key_get.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p,
                                         ctypes.POINTER(ctypes.c_size_t), ctypes.c_char_p, ctypes.c_size_t]
    _cs.crypt_get_cipher.restype = ctypes.c_char_p
    _cs.crypt_get_cipher.argtypes = [ctypes.c_void_p]
    _cs.crypt_get_cipher_mode.restype = ctypes.c_char_p
    _cs.crypt_get_cipher_mode.argtypes = [ctypes.c_void_p]
    _cs.crypt_get_volume_key_size.argtypes = [ctypes.c_void_p]
    _cs.crypt_get_data_offset.restype = ctypes.c_uint64
    _cs.crypt_get_data_offset.argtypes = [ctypes.c_void_p]

if _ssl:
    _ssl.EVP_CIPHER_CTX_new.restype = ctypes.c_void_p
    _ssl.EVP_CIPHER_CTX_free.argtypes = [ctypes.c_void_p]
    _ssl.EVP_CipherInit_ex.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_char_p,
                                       ctypes.c_char_p, ctypes.c_int]
    _ssl.EVP_CipherUpdate.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_int),
                                      ctypes.c_char_p, ctypes.c_int]
    _ssl.EVP_CIPHER_CTX_set_padding.argtypes = [ctypes.c_void_p, ctypes.c_int]
    for _name in ("EVP_aes_128_xts", "EVP_aes_256_xts", "EVP_aes_128_cbc", "EVP_aes_192_cbc", "EVP_aes_256_cbc",
                  "EVP_aes_256_ecb"):
        getattr(_ssl, _name).restype = ctypes.c_void_p


def available():
    """None when libraries are available, otherwise the reason"""
    if not _cs:
        return "libcryptsetup not found (cryptsetup)"
    if not _ssl:
        return "libcrypto not found (OpenSSL)"
    return None


class _Device:
    def __init__(self, path, load=True):
        self.cd = ctypes.c_void_p()
        r = _cs.crypt_init(ctypes.byref(self.cd), path.encode())
        if r < 0:
            raise OSError(-r, "crypt_init(%s)" % path)
        if load:
            r = _cs.crypt_load(self.cd, b"LUKS1", None)
            if r < 0:
                _cs.crypt_free(self.cd)
                raise OSError(-r, "crypt_load(%s)" % path)

    def __enter__(self):
        return self.cd

    def __exit__(self, *args):
        _cs.crypt_free(self.cd)


def _iterations(cd, hash_name, iterations):
    pbkdf = _Pbkdf(b"pbkdf2", hash_name.encode(), 0, iterations, 0, 0, CRYPT_PBKDF_NO_BENCHMARK)
    r = _cs.crypt_set_pbkdf_type(cd, ctypes.byref(pbkdf))
    if r < 0:
        raise OSError(-r, "crypt_set_pbkdf_type")


def fmt(path, passphrase, cipher="aes", mode="xts-plain64", key_bytes=64, hash_name="sha256", iterations=1000):
    with _Device(path, load=False) as cd:
        _iterations(cd, hash_name, iterations)
        params = _Params(hash_name.encode(), 0, None)
        r = _cs.crypt_format(cd, b"LUKS1", cipher.encode(), mode.encode(), None, None, key_bytes,
                             ctypes.byref(params))
        if r < 0:
            raise OSError(-r, "crypt_format")
        r = _cs.crypt_keyslot_add_by_volume_key(cd, CRYPT_ANY_SLOT, None, 0, passphrase, len(passphrase))
        if r < 0:
            raise OSError(-r, "crypt_keyslot_add_by_volume_key")
        return r


def add_key(path, passphrase, new_passphrase, slot=CRYPT_ANY_SLOT, hash_name="sha256", iterations=1000):
    with _Device(path) as cd:
        _iterations(cd, hash_name, iterations)
        r = _cs.crypt_keyslot_add_by_passphrase(cd, slot, passphrase, len(passphrase), new_passphrase,
                                                len(new_passphrase))
        if r < 0:
            raise OSError(-r, "crypt_keyslot_add_by_passphrase")
        return r


def check_key(path, passphrase):
    with _Device(path) as cd:
        r = _cs.crypt_activate_by_passphrase(cd, None, CRYPT_ANY_SLOT, passphrase, len(passphrase), 0)
        return r if r >= 0 else None


def volume_key(path, passphrase):
    with _Device(path) as cd:
        size = ctypes.c_size_t(_cs.crypt_get_volume_key_size(cd))
        key = ctypes.create_string_buffer(size.value)
        r = _cs.crypt_volume_key_get(cd, CRYPT_ANY_SLOT, key, ctypes.byref(size), passphrase, len(passphrase))
        if r < 0:
            raise OSError(-r, "crypt_volume_key_get")
        return key.raw[:size.value]


def info(path):
    with _Device(path) as cd:
        return {"cipher": _cs.crypt_get_cipher(cd).decode(), "mode": _cs.crypt_get_cipher_mode(cd).decode(),
                "key_bytes": _cs.crypt_get_volume_key_size(cd), "offset": _cs.crypt_get_data_offset(cd)}


def _evp(name, key, iv, data, encrypt):
    ctx = _ssl.EVP_CIPHER_CTX_new()
    try:
        if _ssl.EVP_CipherInit_ex(ctx, getattr(_ssl, name)(), None, key, iv, 1 if encrypt else 0) != 1:
            raise OSError("EVP_CipherInit_ex(%s)" % name)
        _ssl.EVP_CIPHER_CTX_set_padding(ctx, 0)
        out = ctypes.create_string_buffer(len(data) + 32)
        n = ctypes.c_int(0)
        if _ssl.EVP_CipherUpdate(ctx, out, ctypes.byref(n), data, len(data)) != 1:
            raise OSError("EVP_CipherUpdate(%s)" % name)
        return out.raw[:n.value]
    finally:
        _ssl.EVP_CIPHER_CTX_free(ctx)


def crypt_sectors(mode, key, data, first_sector, encrypt):
    """sector cipher of dm-crypt (512-byte sectors): xts-plain64, xts-plain, cbc-essiv:sha256, cbc-plain64,
       cbc-plain"""
    out = []
    essiv = hashlib.sha256(key).digest() if mode == "cbc-essiv:sha256" else None
    for i in range(0, len(data), SECTOR_SIZE):
        sector = first_sector + i // SECTOR_SIZE
        if mode.endswith("plain"):
            iv = struct.pack("<I", sector & 0xFFFFFFFF) + bytes(12)
        else:
            iv = struct.pack("<Q", sector) + bytes(8)
        block = data[i:i + SECTOR_SIZE]
        if mode.startswith("xts"):
            out.append(_evp("EVP_aes_%u_xts" % (len(key) * 4), key, iv, block, encrypt))
        else:
            if essiv:
                iv = _evp("EVP_aes_256_ecb", essiv, None, iv, True)
            out.append(_evp("EVP_aes_%u_cbc" % (len(key) * 8), key, iv, block, encrypt))
    return b"".join(out)


def write_data(path, passphrase, data, first_sector=0):
    key = volume_key(path, passphrase)
    i = info(path)
    enc = crypt_sectors(i["mode"], key, data, first_sector, True)
    with open(path, "r+b") as f:
        f.seek((i["offset"] + first_sector) * SECTOR_SIZE)
        f.write(enc)


def read_data(path, passphrase, size=None):
    key = volume_key(path, passphrase)
    i = info(path)
    with open(path, "rb") as f:
        f.seek(i["offset"] * SECTOR_SIZE)
        enc = f.read() if size is None else f.read(size)
    enc = enc[:len(enc) - len(enc) % SECTOR_SIZE]
    return crypt_sectors(i["mode"], key, enc, 0, False)
