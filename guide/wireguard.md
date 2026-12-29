# Remote access by WireGuard

The device is a WireGuard "server": phones and laptops with the standard
WireGuard application connect to it through the internet and use its programs
(HTTP server, `telnetd`, `ftpd`, MQTT broker) by an encrypted tunnel. Programs do
not need any change, they accept connections of all interfaces.

```
phone 10.8.0.2 ))) internet ((( router (public address) --- UDP 51820 --> device 192.168.0.200
      \______________________ tunnel ______________________________________/ 10.8.0.1
```

Properties of this implementation:

- connections are started by the clients only, the device needs a public address
  or a forwarded port of the router,
- clients have access only to the address of the device in the tunnel: packets are
  not forwarded to other networks nor between clients,
- IPv4 only,
- works with lwIP on any interface.

## Kernel configuration

`Home > Network` (`network_flags.h`, `wireguard_flags.h`):

| Flag | Default | Meaning |
|---|---|---|
| `__ENABLE_WIREGUARD__` | `_NO_` | WireGuard, needs TCP/IP and `__ENABLE_URANDOM__` |
| `__WIREGUARD_MAX_PEERS__` | 4 | number of clients, about 0.8 KiB of RAM each |
| `__WIREGUARD_QUEUE_LENGTH__` | 8 | packets waiting for encryption and, separately, for decryption, up to 1.5 KiB of RAM each |
| `__WIREGUARD_THREAD_STACKSIZE__` | 2 KiB | thread of the interface |

`__NETWORK_LWIP_SINGLE_NETIF__` must be 0. The TCP/IP stack of hardware sockets
(`__ENABLE_TCPIP_HW_SOCKETS__`, W5500) cannot be used. Small devices (256 KiB of RAM): 2 to 4
clients, queue of 4 packets, smaller TCP window (`__NETWORK_TCP_WND__`,
`__NETWORK_TCP_SND_BUF__`).

Memory is allocated when the interface is configured. Cost with 4 clients: about
13 KiB of flash, about 6 KiB of RAM and packets in the queues. All calculations are
done by software (ChaCha20-Poly1305, X25519), hardware AES is not used.

`/dev/urandom` must exist. Keys are safe only when the MCU has the hardware
generator (RNG); without it (STM32F1, F3, some F4) write a secret seed to
`/dev/urandom` at start (`urandom_ioctl.h`) or create keys on PC.

The appset needs the programs `netmgr` and `wg` (`programs/wg.mk`).

## Keys

Each side has a private key (never leaves the device) and a public key given to
the other side. A preshared key (PSK) of the client is optional: additional
protection also against recording of data for future quantum computers.

On the device:

```
wg genkey > /mnt/conf/wg0.key
chmod 600 /mnt/conf/wg0.key
wg pubkey < /mnt/conf/wg0.key              # public key for clients
wg genpsk > /mnt/conf/wg0-phone.psk        # optional
chmod 600 /mnt/conf/wg0-phone.psk
```

The files must be on a file system with permissions (ext, flatfs, eefs, not FAT).
Who has the card can read the key: use an encrypted volume
([crypt.md](crypt.md)) when the card can be stolen.

The private key of the client is created by its application.

## Configuration of the device

Sections of the `netmgr` configuration file:

```ini
[interface:wg0]
type = wireguard
private_key_file = /mnt/conf/wg0.key
listen_port = 51820

[IP:wg0]
mode = static
address = 10.8.0.1
netmask = 255.255.255.0

[peer:wg0:phone]
public_key = <public key of phone>
psk_file = /mnt/conf/wg0-phone.psk
address = 10.8.0.2

[peer:wg0:laptop]
public_key = <public key of laptop>
address = 10.8.0.3
```

- Each client has its own key and address. The same key on two devices at the
  same time does not work.
- `psk_file` is optional. `netmask` of the peer too (default: one address).
- The tunnel network must be different from the home network and from networks used
  by clients (avoid 192.168.0.x and 192.168.1.x).
- When the file system with keys is mounted later than `netmgr` is started, the
  configuration is repeated every 2 seconds.

`netmgr --conf-reload` applies changes. Connections of unchanged clients and
networks with unchanged configuration are not interrupted. To remove a client (lost
phone) delete its section and reload.

## Router

- Fixed address of the device: static in `netmgr.conf` or reserved in DHCP.
- Forward ("virtual server") **UDP** port 51820 to the device. Do not forward ports
  of HTTP, telnet or FTP.
- If the public address changes, use DDNS and write the name in the client.
- The WAN address of the router must be the same as the address seen from the
  internet. Otherwise the provider uses CGNAT and forwarding does not work.

## Client

```ini
[Interface]
PrivateKey = <created by application>
Address = 10.8.0.2/32

[Peer]
PublicKey = <public key of device>
PresharedKey = <content of wg0-phone.psk, if used>
Endpoint = home.example.com:51820
AllowedIPs = 10.8.0.1/32
```

`AllowedIPs` with only the address of the device: other traffic of the phone does
not use the tunnel.

## Checking

```
wg                 # clients: address, time of the last handshake, transfer
ifconfig wg0       # state of the interface
ping 10.8.0.1      # from the client
```

| Problem | Reason |
|---|---|
| no `latest handshake` | packets do not reach the device (router, CGNAT, port, UDP) or keys/PSK are not correct: the device never answers to unknown clients |
| handshake, but no answer to ping | `Address` of the client differs from `address` of its section, or `AllowedIPs` does not contain 10.8.0.1 |
| does not work from the home network | the router does not support access to its public address from inside (NAT loopback): test by LTE |
| `No such file or directory` for `wg0` in messages of `netmgr` | kernel without `__ENABLE_WIREGUARD__` |

## Security notes

- Access to the tunnel is not a login: keep passwords of HTTP, telnet and FTP.
- Programs still listen in the home network too. Listening only at 10.8.0.1 does
  not limit a program to the tunnel: lwIP accepts packets to any own address from
  every interface.
- The protocol implementation (`wireguard-lwip`) is much less reviewed than
  WireGuard of Linux.

## Tests

`make test-sim SIMTEST_OPTS="--tap tap0 wireguard"`: client `tools/wgpeer.py`
(independent implementation in Python). A real client can be connected to the
simulator the same way: endpoint `192.168.77.2:51820`.
