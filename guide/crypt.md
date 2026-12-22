# Encrypted volumes (LUKS1)

The CRYPT driver of the kernel opens encrypted partitions in the LUKS1 format,
the same format as Linux `cryptsetup`/dm-crypt. A volume prepared on a Linux PC
is opened by the device, and a volume formatted by the device is opened on the
PC. An open volume is a block device (`/dev/mapper/<name>`): a file system is
created and mounted on it as on any other partition, and all data written to
the card under it are encrypted.

Typical use: the data partition of an SD card is encrypted, the card is
prepared on the PC (or by the device) and the device opens it at start with a
key file kept in the internal flash.

## Supported volumes

| Parameter | Supported | Linux `cryptsetup` option |
|---|---|---|
| format | LUKS1 only (not LUKS2) | `--type luks1` (required, LUKS2 is the default of Linux) |
| cipher | `aes-xts-plain64` (default), `aes-xts-plain`, `aes-cbc-essiv:sha256`, `aes-cbc-plain64`, `aes-cbc-plain` | `--cipher` |
| volume key | XTS: 512 (default) or 256 bits; CBC: 128 to 256 bits | `--key-size` |
| hash of PBKDF2 | `sha256` (default) or `sha1` (not `sha512`, `ripemd160`, `whirlpool`) | `--hash` |
| key slots | 8, PBKDF2 | |
| sector size | 512 bytes | (LUKS1 has only 512) |

The device computes AES and SHA by the CRYPTO driver: by the hardware CRYP and
HASH of STM32F4/F7/H7 MCUs that have them, otherwise in software, with the
same results.

## Iterations: the most important setting

The time of opening a volume is given by the number of PBKDF2 iterations of the
key slot. Linux `cryptsetup` measures them on the PC (by default 2 seconds of a
fast CPU, i.e. hundreds of thousands or millions of iterations): such a volume
opens on a microcontroller in minutes. A volume for the device must be created
with a fixed number of iterations:

```
--pbkdf-force-iterations <n>     # luksFormat and luksAddKey, minimum 1000
```

- Random key file (not typed by a person): the minimum 1000 is enough, the key
  itself cannot be guessed.
- Passphrase typed by a person: as many iterations as the opening time on the
  device allows. `cryptsetup benchmark` on the device shows PBKDF2 iterations
  per second (and whether the hardware computes them).
- A key slot added by the device (`cryptsetup luksFormat`/`luksAddKey` on the
  device, option `-i <ms>`, default 1000 ms) is measured on the device itself.

With `--pbkdf-force-iterations` Linux also sets the iterations of the volume key
digest to 1000; `luksDump` shows both (`MK iterations` and `Iterations` of each
key slot).

## Keys

| Key | What it is | Created by | Kept on the PC | Kept on the device |
|---|---|---|---|---|
| passphrase | text typed when the volume is opened | `luksFormat`, `luksAddKey` | by the person | **no** (typed on the console) |
| key file | random binary file, the whole file is the key | `head -c 64 /dev/urandom > data.key`, added by `luksAddKey` | yes, secret | internal flash (ROMFS or flash file system), read protection |
| header backup | copy of the LUKS header with all key slots | `luksHeaderBackup` (Linux only) | yes, secret | no |

- The key file must never be stored on the encrypted card itself, nor on any
  other external memory of the device: the encryption would protect nothing.
- In the internal flash the key is protected only by the read protection of
  the MCU (RDP of STM32). Without it the key can be read through the debug
  port.
- Keep at least two key slots (e.g. key file of the devices and a service
  passphrase). When all keys are lost, the data cannot be recovered.
- The header holds the key slots: a damaged header (first sectors of the
  partition) means lost data even with a known key. Keep its backup.

## Preparing a volume on Linux

Example: the card is `/dev/sdX` on the PC, the encrypted volume is its
partition 2. On the device the card has the node `/dev/sd0` and the partition
`/dev/sd0p2` (names given by the initialization of the device, e.g. the PART
driver of `initsys` units).

1. Partition table (GPT or MBR), e.g. by `fdisk` or `gdisk`:

   ```
   sudo fdisk /dev/sdX
   ```

2. LUKS1 volume:

   ```
   sudo cryptsetup luksFormat --type luks1 \
        --cipher aes-xts-plain64 --key-size 512 --hash sha256 \
        --pbkdf-force-iterations 1000 /dev/sdX2
   ```

   Asks for confirmation (`YES`) and a passphrase (the first key slot). For a
   volume opened only by a key file, use `--key-file data.key` here instead of
   the passphrase and add the service passphrase in step 4.

3. File system on the open volume (ext2/ext3/ext4 of `mkfs.ext4` and
   `mkfs.ext2` work on the device; FAT also works, mounted as `fatfs`):

   ```
   sudo cryptsetup open /dev/sdX2 data
   sudo mkfs.ext4 -L data /dev/mapper/data
   sudo mount /dev/mapper/data /mnt
   # copy data
   sudo umount /mnt
   sudo cryptsetup close data
   ```

4. Key file of the device (and other keys), with the same iterations rule:

   ```
   head -c 64 /dev/urandom > data.key
   sudo cryptsetup luksAddKey --pbkdf-force-iterations 1000 /dev/sdX2 data.key
   ```

   `luksAddKey` asks for an existing key (passphrase, or `--key-file`).

5. Header backup:

   ```
   sudo cryptsetup luksHeaderBackup /dev/sdX2 --header-backup-file data-header.img
   ```

   Restore after damage: `cryptsetup luksHeaderRestore /dev/sdX2 --header-backup-file data-header.img`.

6. Check before the card goes to the device:

   ```
   sudo cryptsetup luksDump /dev/sdX2
   ```

   `Version: 1`, `Hash spec: sha256` (or `sha1`), cipher from the table above
   and small iterations of the used key slots.

The same card can be prepared for many devices by copying the whole partition
(`dd`): all copies have the same volume key and the same key slots.

## Preparing a volume on the device

Kernel configuration: `__ENABLE_CRYPTO__` and `__ENABLE_CRYPT__`
(configtool: drivers), programs `cryptsetup` (and `mkext` for ext file
systems) in the appset (`programs/cryptsetup.mk`).

```
cryptsetup luksFormat /dev/sd0p2
cryptsetup open /dev/sd0p2 data
mkext -e 4 -j -i /dev/mapper/data
mount /dev/mapper/data ext4fs /mnt
```

The program has the actions and options of Linux `cryptsetup` (`cryptsetup`
without arguments lists them): `luksFormat`, `open`, `close`, `status`,
`luksDump`, `luksAddKey`, `luksKillSlot`, `isLuks`, `benchmark`; options
`-c`, `-s`, `-h`, `-i`, `--pbkdf-force-iterations`, `-d` (key file, `-` for
one line of standard input), `-S` (key slot), `--wrbuf`, `-q`. The defaults
are the defaults of Linux (aes-xts-plain64, 512-bit key, sha256); iterations
are measured on the device (`-i`, 1000 ms). Header backup is not available on
the device: make it on the PC.

## Using the volume on the device

By hand (passphrase typed on the console):

```
cryptsetup open /dev/sd0p2 data
mount /dev/mapper/data ext4fs /mnt
...
umount /mnt
cryptsetup close data
```

`close` is refused while the volume is mounted; it erases the keys from RAM.
`cryptsetup status data` shows the state.

At start with the key file: the driver opens the volume at its initialization
when the configuration has `keyfile`. In code:

```c
driver_init("CRYPT", 0, 0, "/dev/mapper/data", "path=/dev/sd0p2,keyfile=/etc/keys/data.key");
mount("ext4fs", "/dev/mapper/data", "/mnt/data", "");
```

or by units of `initsys` (`packages/dnx/apps/initsys/README.md`):

```
# data-crypt.driver: encrypted partition opened by key file
description = Encrypted data partition
module = CRYPT
node = /dev/mapper/data
config = path=/dev/sd0p2,keyfile=/etc/keys/data.key
after = sd0

# data.mount
description = Data partition
type = ext4fs
source = /dev/mapper/data
target = /mnt/data
after = data-crypt
```

Each open volume is one instance of the driver: the next volume gets other
major or minor numbers (`major`/`minor` of the unit, arguments of
`driver_init()`). Keys of the configuration string: `path`, `keyfile`, `slot`,
`wrbuf`, `random` (documentation of the driver:
`kernel/src/drivers/crypt/crypt_ioctl.h`).

## Reading the card on a PC

```
sudo cryptsetup open /dev/sdX2 data          # passphrase, or --key-file data.key
sudo mount /dev/mapper/data /mnt
sudo e2fsck -f /dev/mapper/data              # check (not mounted)
```

## Performance

- `cryptsetup benchmark` on the device: PBKDF2 iterations per second, speed of
  the cipher and the line `# Hardware:` with functions computed by hardware.
- Write buffer: every write of the buffer is one request to the card. The
  default 4 KiB works; 16 to 32 KiB give nearly the full speed of the card
  (`--wrbuf 16384` of `open`, `wrbuf=16384` of the configuration string; RAM of
  the instance).
- XTS with a 512-bit key (AES-256) is a little slower than a 256-bit key
  (AES-128); both are standard.

## Tests

`tools/simtest.py "crypt"` (part of `make test-sim`): the driver and
`cryptsetup` on a host disk of the simulator, volumes formatted on the host by
libcryptsetup (`tools/luks1.py`: XTS with ext2, CBC-ESSIV with SHA-1 and a
binary key file) opened by the simulator, and volumes of the simulator checked
on the host by libcryptsetup and `e2fsck`. Tests of host volumes are skipped
without libcryptsetup (the Docker image has the `cryptsetup` package).
