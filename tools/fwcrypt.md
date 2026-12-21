# fwcrypt: encrypted and signed firmware files

`tools/fwcrypt.py` encrypts and signs any file (firmware image, `.fpkg`
update package, archive) on the PC. The device verifies and decrypts it with
the library `packages/dnx/libs/fwcrypt` (or the program `fwcrypt`), using the
CRYPTO driver (`/dev/crypto`).

- Encryption: AES-256-CTR, random initial counter block in each file.
- Signature: Ed25519 of SHA-256 of header and cipher text (encrypt-then-sign:
  the encrypted file is signed, it can be verified without the AES key).
- Device: SHA-256 and AES by `/dev/crypto` (hardware CRYP/HASH when the CPU
  has it), Ed25519 verification in software (once per file).

## Keys

| File | Purpose | How to create | PC (build/release) | Device |
|------|---------|---------------|--------------------|--------|
| `sign.pem` | Ed25519 private key (signing) | `openssl genpkey -algorithm ed25519 -aes256 -out sign.pem` (with password) or `tools/fwcrypt.py genkey --sign-key sign.pem` (without password) | **yes, only here** | **never** |
| `sign.pub` | Ed25519 public key (verification) | `openssl pkey -in sign.pem -pubout -out sign.pub` or `tools/fwcrypt.py genkey --sign-key sign.pem --pub-key sign.pub` | yes | **yes**, internal flash (code or ROMFS) |
| `fw.aes` | AES-256 key (encryption, decryption) | `openssl rand -out fw.aes 32` or `tools/fwcrypt.py genkey --aes-key fw.aes` | **yes, secret** | **yes**, internal flash (code or ROMFS), read protection |

All three at once (signing key without password):

```sh
tools/fwcrypt.py genkey --aes-key fw.aes --sign-key sign.pem --pub-key sign.pub
```

Rules:

- `sign.pem` never goes to the device or to a repository. Whoever has it can
  release firmware that devices accept.
- The public key is not secret, but it must not be replaceable: keep it in
  internal flash (code or ROMFS), not in a writable file system (SD card).
  With a replaced public key an attacker signs his own files.
- The AES key is secret on both sides. On the device it is protected only by
  the read protection of the flash (RDP). A leaked AES key exposes the
  firmware content, but does not allow forged updates (that needs
  `sign.pem`).
- Keep offline backups of `sign.pem` and `fw.aes`: devices in the field
  accept updates only with these keys.
- Keep the keys outside the repository (e.g. `~/fwkeys/`, mode 0600). Files
  generated for the device (`fwkeys.h`, `fw.aes.bin`) contain the AES key:
  create them in the release build only, do not commit them.

### Key formats

| Key | PC | Device |
|-----|----|--------|
| `sign.pem` | PEM (PKCS#8, optionally encrypted) | - |
| `sign.pub` | PEM (SubjectPublicKeyInfo), DER or 32 bytes raw | 32 bytes raw |
| `fw.aes` | 32 bytes raw (or text: 64 hexadecimal digits) | 32 bytes raw |

The device does not parse PEM: `fwcrypt_new()` takes pointers to 32-byte
raw keys, the program `fwcrypt` reads files of exactly 32 bytes. Conversion:

```sh
tools/fwcrypt.py export --aes-key fw.aes --pub-key sign.pub --aes-bin fw.aes.bin --pub-bin sign.pub.bin
# or with openssl only: the last 32 bytes of DER are the raw public key
openssl pkey -pubin -in sign.pub -outform DER | tail -c 32 > sign.pub.bin
```

A key created by `openssl rand -out fw.aes 32` is already raw.

### Keys on the device

**In code** (bootloader or update program): C header with arrays
`FWCRYPT_AES_KEY[32]` and `FWCRYPT_PUBLIC_KEY[32]` (prefix `--c-name`):

```sh
tools/fwcrypt.py export --aes-key fw.aes --pub-key sign.pub --c-header fwkeys.h
```

Give both keys in one call: each call with the same `--c-header` overwrites
the file.

**In ROMFS** (internal flash with RDP): keys can be changed by rebuilding the
ROMFS only.

```sh
tools/fwcrypt.py export --aes-key fw.aes --pub-key sign.pub \
    --aes-bin <romfs dir>/etc/fw.aes.bin --pub-bin <romfs dir>/etc/sign.pub.bin
```

Conditions:

- only internal flash: ROMFS in external memory (QSPI) is not covered by RDP;
- RDP protects against the debugger, not against the system: every process
  can read a ROMFS file. Give `fw.aes.bin` mode 0400 and owner root, and do
  not expose `/etc` by network services (`ftpd`, `httpsrv`, `telnetd`, root
  login);
- every path that writes the ROMFS partition (update package, bootloader,
  flash tools) must verify the signature first, otherwise an attacker writes
  a ROMFS with his own public key.

Keys compiled into code are not readable as files, so the second condition
does not apply to them. RDP level 1 can be attacked on some STM32 series
(fault injection); level 2 is stronger but irreversible. This applies to both
places.

## Encrypt and sign

```sh
tools/fwcrypt.py pack -i build/example/example_app.bin -o fw-3.12.1.dfw \
    --aes-key ~/fwkeys/fw.aes --sign-key ~/fwkeys/sign.pem --fw-version 0x030c0100 [--flags N]
```

- Any input file. `--fw-version` and `--flags` are 32-bit user values stored
  in the header (e.g. downgrade protection in the update program).
- Signing key with password: the program asks for it, in scripts use
  `--passin env:FWSIGN_PASS` (also `pass:`, `file:`, the syntax of openssl).
- Each call generates a new random initial counter block, so the output
  differs for the same input.

Check before release:

```sh
tools/fwcrypt.py verify -i fw-3.12.1.dfw --pub-key ~/fwkeys/sign.pub
tools/fwcrypt.py verify -i fw-3.12.1.dfw --pub-key ~/fwkeys/sign.pub --aes-key ~/fwkeys/fw.aes -o check.bin
tools/fwcrypt.py info -i fw-3.12.1.dfw
```

Without the tool, by openssl only (payload size `N` from header bytes 16..23):

```sh
head -c $((64 + N)) fw.dfw | openssl dgst -sha256 -binary > digest
tail -c +$((64 + N + 1)) fw.dfw | head -c 64 > sig
openssl pkeyutl -verify -pubin -inkey sign.pub -rawin -in digest -sigfile sig
```

### Backend

Python module `cryptography` when installed, otherwise the `openssl` program
(1.1.1 or newer; the Docker image has openssl). Select by `--backend
python|openssl`. The openssl backend passes the AES key to `openssl enc -K`
on the command line (visible in the process list of the build machine); use
the `cryptography` module on shared machines.

## Device

### Program `fwcrypt`

```sh
fwcrypt info /mnt/sd/fw-3.12.1.dfw
fwcrypt verify -p /etc/sign.pub.bin /mnt/sd/fw-3.12.1.dfw
fwcrypt decrypt -p /etc/sign.pub.bin -k /etc/fw.aes.bin /mnt/sd/fw-3.12.1.dfw /tmp/fw.bin
```

Exit status 0 (OK), 1 (error: `signature not valid`, `other AES key`, `not a
firmware file or unsupported format`, file errors), 2 (wrong arguments).

### Library

Add `libs/fwcrypt.mk` to the appset (`LIB_ROOT_FWCRYPT = $(PACKAGES)/dnx/libs/`,
`include $(PACKAGES)/dnx/libs/fwcrypt/Makefile.in`); the kernel needs the
CRYPTO driver (`/dev/crypto`).

```c
#include <fwcrypt.h>
#include "fwkeys.h"

static int write_flash(void *arg, uint64_t offset, const void *data, size_t len)
{
        /* program data at offset of the target partition, return 0 or errno */
}

fwcrypt_info_t info;
fwcrypt_t *ctx = fwcrypt_new(FWCRYPT_AES_KEY, FWCRYPT_PUBLIC_KEY);   /* NULL AES key: verification only */
int err = ctx ? fwcrypt_decrypt(ctx, "/mnt/sd/fw-3.12.1.dfw", write_flash, arg, &info) : errno;
fwcrypt_delete(ctx);

if (err == 0) {
        /* only now: activate the new image */
}
```

Functions: `fwcrypt_new()`, `fwcrypt_delete()`, `fwcrypt_read_info()`
(header, no verification), `fwcrypt_verify()`, `fwcrypt_decrypt()` (output
callback), `fwcrypt_decrypt_to_file()` (output file removed on error).

Results (0 or errno value):

| Value | Meaning |
|-------|---------|
| `EINVAL` | not a file of this format, unsupported version or algorithm, file too short |
| `EACCES` | signature not valid, file signed by other key, file changed between passes |
| `EPERM` | file encrypted by other AES key |
| other | memory, file, `/dev/crypto` errors, value returned by output callback |

Decryption verifies the signature of the whole file first (pass 1), output
gets data only after that. Pass 2 reads the header again (it must be equal),
hashes the file again while decrypting and returns `EACCES` at the end when
the file changed between passes. Use written data only when the function
returned 0.

Resources: about 2 KiB of stack and 2.5 KiB of heap for Ed25519, 2 × 2 KiB
I/O buffers (aligned to the data cache line), about 7 KiB of flash
(stm32h7, `-Os`). The file can be stored on a raw partition: data after the
signature are ignored. Payload size limit: 2 GiB.

## File format (version 1)

Numbers are little endian; details in `packages/dnx/libs/fwcrypt/fwcrypt.h`.

| Offset | Size | Field |
|--------|------|-------|
| 0 | 8 | magic `DNXFWENC` |
| 8 | 2 | format version (1) |
| 10 | 2 | header size (64) |
| 12 | 1 | cipher (1: AES-256-CTR, 128-bit big endian counter) |
| 13 | 1 | signature (1: Ed25519 of SHA-256 of header and payload) |
| 14 | 2 | reserved (0) |
| 16 | 8 | payload size N |
| 24 | 4 | firmware version (user value) |
| 28 | 4 | flags (user value) |
| 32 | 16 | initial counter block (random) |
| 48 | 8 | AES key ID: SHA-256(AES key)[0..7] |
| 56 | 8 | signing key ID: SHA-256(Ed25519 public key)[0..7] |
| 64 | N | payload encrypted by AES-256-CTR |
| 64 + N | 64 | Ed25519 signature of SHA-256(bytes 0 .. 64 + N - 1) |

## Tests

`tools/simtest.py "fwcrypt"` (part of `make test-sim`):

- `fwcrypt: verify and decrypt`: files of 0, 1, 2048, 2049, 100003 bytes and
  carry of the CTR counter over 64 and 128 bits, decrypted in dnx and compared
  on the host;
- `fwcrypt: rejected files`: damaged payload, header and signature, other
  signing or AES key, truncated and foreign file; output file removed.
