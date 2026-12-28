"""
@file    usbip_device.py

@author  Daniel Zorychta

@brief   USB device for tests of the USBH driver in the simulator (option
         --usbip-attach).

         UsbipDevice is a minimal server of the USB/IP protocol with one device:
         mass storage (bulk-only transport, SCSI commands) on data in memory.
         UsbipFunctions is a device with serial ports (SerialPort: CDC-ACM and
         adapters FTDI, CP210x, CH340, PL2303, received data is sent back) and HID
         interfaces (HidInterface: reports are sent by the test), XboxPad: gamepad
         with Xbox 360 protocol.
         Classes work in own threads, the device is connected when the server is
         started and disconnected when it is stopped. Faults of the device are
         set by the test (method fault).

@note    MIT License

         Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>

         Permission is hereby granted, free of charge, to any person obtaining
         a copy of this software and associated documentation files (the
         "Software"), to deal in the Software without restriction, including
         without limitation the rights to use, copy, modify, merge, publish,
         distribute, sublicense, and/or sell copies of the Software, and to
         permit persons to whom the Software is furnished to do so, subject to
         the following conditions:

         The above copyright notice and this permission notice shall be included
         in all copies or substantial portions of the Software.

         THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
         OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
         FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
         THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
         OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
         ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
         OTHER DEALINGS IN THE SOFTWARE.
"""

import socket
import struct
import threading
import time

EPIPE = -32
EPROTO = -71
ECONNRESET = -104

BLOCK = 512

# sense: (key, ASC, ASCQ)
NO_SENSE = (0, 0, 0)
NOT_READY = (2, 0x04, 0x01)
NO_MEDIUM = (2, 0x3A, 0)
MEDIUM_ERROR = (3, 0x11, 0)
INVALID_COMMAND = (5, 0x20, 0)
OUT_OF_RANGE = (5, 0x21, 0)
MEDIUM_CHANGED = (6, 0x28, 0)
WRITE_PROTECTED = (7, 0x27, 0)


class Lun:
    def __init__(self, data, block=BLOCK):
        self.data = data  # bytearray, None: no medium
        self.block = block
        self.read_only = False
        self.sense = NO_SENSE
        self.attention = MEDIUM_CHANGED if data is not None else None  # reported once after power on


class UsbipDevice:
    def __init__(self, luns, vid=0x0951, pid=0x1666, strings=("Kingston", "DataTraveler 3.0", "E0D55EA5"),
                 speed="high", release=0x0100):
        self.luns = luns
        self.release = release
        self.vid, self.pid, self.strings, self.speed = vid, pid, strings, speed
        self.faults = []  # [(command, kind, count)]
        self.log = []     # executed commands (operation codes)
        self.connections = 0
        self.resets = 0   # bulk-only resets
        self.errors = []  # protocol errors of the host
        self.lock = threading.Lock()
        self.send_lock = threading.RLock()
        self.pending = {}  # requests of IN endpoints without response: endpoint -> [(sequence number, length)]
        self.listener = None
        self.sock = None
        self.thread = None
        self.port = 0

    # connect device to the port
    def start(self, port=None):
        self.listener = socket.socket()
        self.listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.listener.bind(("127.0.0.1", port or self.port))
        self.port = self.listener.getsockname()[1]
        self.listener.listen(1)
        self.thread = threading.Thread(target=self._serve, args=(self.listener,), daemon=True)
        self.thread.start()

    # disconnect device
    def stop(self):
        listener, self.listener = self.listener, None
        for s in (listener, self.sock):
            if s:
                try:
                    s.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                s.close()
        if self.thread:
            self.thread.join(5)
            self.thread = None

    # next commands (operation code, None: any) are executed incorrectly, kinds:
    #   hang        no response from now (until the next connection)
    #   sense       command fails with the given sense
    #   stall       data stage is stalled, command fails (medium error)
    #   phase       status of command: phase error
    #   tag         status with incorrect tag
    #   disconnect  device is disconnected (stopped) in data stage
    #   remove      as disconnect, but transfers fail before the hub reports it (device connected to a hub)
    def fault(self, command, kind, count=1, sense=None):
        with self.lock:
            self.faults.append([command, kind, count, sense])

    def _next_fault(self, command):
        with self.lock:
            for f in self.faults:
                if f[0] in (None, command):
                    f[2] -= 1
                    if f[2] == 0:
                        self.faults.remove(f)
                    return f[1], f[3]
        return None, None

    # ----------------------------------------------------------------------------------------------
    # descriptors
    # ----------------------------------------------------------------------------------------------
    def _descriptor(self, dtype, index):
        bulk = 512 if self.speed == "high" else 64
        if dtype == 1:
            return struct.pack("<BBHBBBBHHHBBBB", 18, 1, 0x0200, 0, 0, 0, 64, self.vid, self.pid, self.release,
                               *(i + 1 if s else 0 for i, s in enumerate(self.strings)), 1)
        if dtype == 2:
            count, body = self._interfaces(bulk)
            return struct.pack("<BBHBBBBB", 9, 2, 9 + len(body), count, 1, 0, 0x80, 100) + body
        if dtype == 3:
            if index == 0:
                return bytes((4, 3, 9, 4))
            if index <= len(self.strings) and self.strings[index - 1]:
                text = self.strings[index - 1].encode("utf-16-le")
                return bytes((2 + len(text), 3)) + text
        return None

    # number and descriptors of interfaces
    def _interfaces(self, bulk):
        return 1, (struct.pack("<BBBBBBBBB", 9, 4, 0, 0, 2, 8, 6, 0x50, 0) +
                   struct.pack("<BBBBHB", 7, 5, 0x81, 2, bulk, 0) + struct.pack("<BBBBHB", 7, 5, 0x02, 2, bulk, 0))

    # control request: (status, data)
    def _control(self, setup, data):
        rtype, request, value, index, length = struct.unpack("<BBHHH", setup)
        if (rtype, request) == (0x80, 6):
            desc = self._descriptor(value >> 8, value & 0xFF)
            if value >> 8 == 1 and self.bad_answers > 0:
                self.bad_answers -= 1
                return 0, bytes.fromhex("0001000000080807")[:length]
            return (0, desc[:length]) if desc else (EPIPE, b"")
        if (rtype, request) == (0x00, 9):
            return 0, b""
        if (rtype, request) == (0x00, 5):
            self.errors.append("SET_ADDRESS sent to USB/IP server")
            return EPIPE, b""
        if (rtype, request) == (0x02, 1):
            self.stalled.discard(index)
            return 0, b""
        return self._class_request(rtype, request, value, index, length, data)

    def _class_request(self, rtype, request, _value, _index, _length, _data):
        if (rtype, request) == (0xA1, 0xFE):
            return 0, bytes((len(self.luns) - 1,))
        if (rtype, request) == (0x21, 0xFF):
            self.resets += 1
            self._bot_reset()
            return 0, b""
        return EPIPE, b""

    # ----------------------------------------------------------------------------------------------
    # mass storage
    # ----------------------------------------------------------------------------------------------
    def _bot_reset(self):
        self.stage = "cbw"
        self.reply = b""      # data for the host
        self.expected = 0     # data from the host
        self.received = bytearray()
        self.csw = None

    def _command(self, cbw):
        sig, tag, length, flags, lun, _ = struct.unpack("<IIIBBB", cbw[:15])
        cdb = cbw[15:31]
        if len(cbw) != 31 or sig != 0x43425355:
            self.errors.append("incorrect CBW")
            return
        self.log.append(cdb[0])
        self.length, self.is_in = length, bool(flags & 0x80)
        self.lun, self.cdb, self.reply, self.received = self.luns[lun], cdb, b"", bytearray()

        kind, sense = self._next_fault(cdb[0])
        self.kind = kind
        if kind == "hang":
            self.hung = True
            return

        ok = True
        if kind in ("sense", "stall"):
            self.lun.sense = sense or MEDIUM_ERROR
            ok = False
        else:
            ok = self._execute()

        status = 0 if ok else 1
        if kind == "phase":
            status = 2
        self.csw = struct.pack("<IIIB", 0x53425355, tag ^ (1 if kind == "tag" else 0), 0 if ok else length, status)

        if length == 0:
            self.stage = "csw"
        elif self.is_in:
            self.stage = "in"
            if not ok and not self.reply:
                self.stalled.add(0x81)
                self.stage = "csw"
        else:
            self.stage = "out"

    # execute command, data of write is stored after the data stage
    def _execute(self):
        lun, cdb, op = self.lun, self.cdb, self.cdb[0]

        if op == 0x03:  # REQUEST SENSE
            key, asc, ascq = lun.sense
            self.reply = bytes((0x70, 0, key, 0, 0, 0, 0, 10, 0, 0, 0, 0, asc, ascq, 0, 0, 0, 0))[:self.length]
            lun.sense = NO_SENSE
            return True

        if op == 0x12:  # INQUIRY
            self.reply = (bytes((0, 0x80, 4, 2, 31, 0, 0, 0)) + b"Kingston" + b"DataTraveler 3.0" + b"PMAP")[:self.length]
            return True

        if lun.data is None:
            lun.sense = NO_MEDIUM
            return False

        if lun.attention:
            lun.sense, lun.attention = lun.attention, None
            return False

        blocks = len(lun.data) // lun.block

        if op == 0x00:  # TEST UNIT READY
            return True

        if op == 0x25:  # READ CAPACITY
            self.reply = struct.pack(">II", blocks - 1, lun.block)
            return True

        if op in (0x28, 0x2A):  # READ, WRITE
            lba, count = struct.unpack(">I", cdb[2:6])[0], struct.unpack(">H", cdb[7:9])[0]
            if count * lun.block != self.length:
                self.errors.append("length of data: %u, blocks: %u" % (self.length, count))
            if lba + count > blocks:
                lun.sense = OUT_OF_RANGE
                return False
            if op == 0x2A and lun.read_only:
                lun.sense = WRITE_PROTECTED
                return False
            self.pos = lba * lun.block
            if op == 0x28:
                self.reply = bytes(lun.data[self.pos:self.pos + self.length])
            return True

        lun.sense = INVALID_COMMAND
        return False

    # transfer of bulk or interrupt endpoint: (status, data), None: no response
    def _transfer(self, _ep, is_in, length, data):
        if self.hung:
            return None
        if not is_in:
            if self.stage == "cbw":
                self._command(data)
                return 0, b""
            if self.stage != "out":
                self.errors.append("OUT transfer in stage " + self.stage)
                return EPIPE, b""
            self.received += data
            if len(self.received) >= self.length:
                if self.kind in ("disconnect", "remove"):
                    raise OSError(self.kind)
                if self.csw[12] == 0:
                    self.lun.data[self.pos:self.pos + self.length] = self.received
                self.stage = "csw"
            return 0, b""

        if 0x81 in self.stalled:
            return EPIPE, b""
        if self.stage == "in":
            if self.kind in ("disconnect", "remove"):
                raise OSError(self.kind)
            part, self.reply = self.reply[:length], self.reply[length:]
            if not self.reply:
                self.stage = "csw"
            return 0, part
        if self.stage == "csw":
            self.stage = "cbw"
            return 0, self.csw
        self.errors.append("IN transfer in stage " + self.stage)
        return EPIPE, b""

    # ----------------------------------------------------------------------------------------------
    # USB/IP server
    # ----------------------------------------------------------------------------------------------
    def _serve(self, listener):
        while self.listener is listener:
            try:
                sock, _ = listener.accept()
            except OSError:
                return
            self.sock = sock
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            try:
                self._session(sock)
            except (OSError, EOFError) as e:
                if str(e) == "disconnect":
                    self.listener = None
                    listener.close()
            sock.close()

    @staticmethod
    def _recv(sock, size):
        data = b""
        while len(data) < size:
            part = sock.recv(size - len(data))
            if not part:
                raise EOFError()
            data += part
        return data

    # state after connection to the host
    def _connected(self):
        self.hung = False
        self._bot_reset()
        for lun in self.luns:
            lun.sense = NO_SENSE
            lun.attention = MEDIUM_CHANGED if lun.data is not None else None

    def _reply(self, sock, seq, status, count, data=b""):
        with self.send_lock:
            sock.sendall(struct.pack(">IIIIIiI20x", 3, seq, 0, 0, 0, status, count) + data)

    # device ID of import reply
    DEVID = 0x00010007
    DEVICE_CLASS = 0
    removed = False  # fault "remove"
    start_time = 0   # time without response after connection to a hub [s]
    started = 0
    bad_descriptors = 0  # incorrect answers to the first requests of device descriptor after connection to a hub
    bad_answers = 0

    # request of USB/IP client: device which executes it, None: no response
    def _find(self, devid):
        if devid != self.DEVID:
            self.errors.append("device ID %08X" % devid)
        return self

    def _attached(self):
        self.removed = False
        self.connections += 1
        self.stalled = set()
        with self.send_lock:
            self.pending = {}
        self._connected()

    # fault "disconnect" of device connected to the hub
    def _disconnected(self, dev):
        pass

    # address is set by the server (hub: devices of the bus)
    def _set_address(self, _dev, _setup):
        return False

    # canceled request
    def _unlink(self, seq):
        for requests in self.pending.values():
            requests[:] = [r for r in requests if r[0] != seq]

    def _session(self, sock):
        _, code, _ = struct.unpack(">HHI", self._recv(sock, 8))
        busid = self._recv(sock, 32).rstrip(b"\0")
        if code != 0x8003 or busid != b"1-1":
            sock.sendall(struct.pack(">HHI", 0x0111, 3, 1))
            return

        self._attached()

        sock.sendall(struct.pack(">HHI", 0x0111, 3, 0) +
                     struct.pack(">256s32sIIIHHHBBBBBB", b"/sys/devices/test", b"1-1", 1, 7,
                                 {"low": 1, "full": 2, "high": 3}[self.speed], self.vid, self.pid, self.release,
                                 self.DEVICE_CLASS, 0, 0, 0, 1, 1))

        while True:
            hdr = self._recv(sock, 48)
            cmd, seq, devid, is_in, ep, _, length = struct.unpack(">IIIIIII", hdr[:28])
            if cmd == 2:
                unlinked = struct.unpack(">I", hdr[20:24])[0]
                with self.send_lock:
                    self._unlink(unlinked)
                    sock.sendall(struct.pack(">IIIIIi24x", 4, seq, 0, 0, 0, ECONNRESET))
                continue
            data = b"" if is_in else self._recv(sock, length)
            with self.send_lock:
                dev = self._find(devid)
                if dev and ep == 0 and self._set_address(dev, hdr[40:48]):
                    self._reply(sock, seq, 0, 0)
                elif dev:
                    try:
                        if dev.removed:
                            raise OSError("removed")
                        if time.time() < dev.started:
                            self._reply(sock, seq, EPROTO, 0)
                            continue
                        dev._request(sock, seq, ep, bool(is_in), length, hdr[40:48], data)
                    except OSError as e:
                        if dev is not self and str(e) in ("remove", "removed"):
                            if not dev.removed:
                                dev.removed = True
                                threading.Timer(0.4, self._disconnected, (dev,)).start()
                            self._reply(sock, seq, EPROTO, 0)
                            continue
                        if dev is self or str(e) != "disconnect":
                            raise
                        self._disconnected(dev)

    def _request(self, sock, seq, ep, is_in, length, setup, data):
        result = self._control(setup, data) if ep == 0 else self._transfer(ep, is_in, length, data)
        if result is None:
            if is_in:
                self.pending.setdefault(ep, []).append((seq, length))
            return
        status, reply = result
        self._reply(sock, seq, status, len(reply) if is_in else (length if status == 0 else 0), reply)


# serial port, kind: acm, ftdi, cp210x, ch34x, pl2303
class SerialPort:
    IDS = {"acm": (0x0483, 0x5740, 0x0200), "ftdi": (0x0403, 0x6001, 0x0600), "cp210x": (0x10C4, 0xEA60, 0x0100),
           "ch34x": (0x1A86, 0x7523, 0x0264), "pl2303": (0x067B, 0x23A3, 0x0100)}

    def __init__(self, kind):
        self.kind = kind
        self.settings = {}  # last values set by the host: baud, format, lines
        self.requests = 0   # number of requests which change settings
        self.echo = True
        self.received = bytearray()
        self.queue = bytearray()

    def open(self, itf, ep):
        self.itf, self.ep = itf, ep
        self.settings, self.queue = {}, bytearray()

    def interfaces(self):
        return 2 if self.kind == "acm" else 1

    def descriptors(self, bulk):
        notif = struct.pack("<BBBBHB", 7, 5, 0x80 | (self.ep + 1), 3, 8, 16)
        data = (struct.pack("<BBBBHB", 7, 5, self.ep, 2, bulk, 0) +
                struct.pack("<BBBBHB", 7, 5, 0x80 | self.ep, 2, bulk, 0))
        if self.kind == "acm":
            return (struct.pack("<BBBBBBBBB", 9, 4, self.itf, 0, 1, 2, 2, 0, 0) + bytes((5, 0x24, 0, 0x10, 1)) +
                    bytes((5, 0x24, 1, 0, self.itf + 1)) + bytes((4, 0x24, 2, 6)) +
                    bytes((5, 0x24, 6, self.itf, self.itf + 1)) + notif +
                    struct.pack("<BBBBBBBBB", 9, 4, self.itf + 1, 0, 2, 10, 0, 0, 0) + data)
        if self.kind == "ch34x":
            return struct.pack("<BBBBBBBBB", 9, 4, self.itf, 0, 3, 0xFF, 1, 2, 0) + data + notif
        if self.kind == "pl2303":
            return struct.pack("<BBBBBBBBB", 9, 4, self.itf, 0, 3, 0xFF, 0, 0, 0) + notif + data
        return struct.pack("<BBBBBBBBB", 9, 4, self.itf, 0, 2, 0xFF, 0xFF if self.kind == "ftdi" else 0,
                           0xFF if self.kind == "ftdi" else 0, 0) + data

    def _set(self, **values):
        self.settings.update(values)
        self.requests += 1
        return 0, b""

    # (status, data), None: request of other function
    def request(self, rtype, request, value, index, length, data):
        if self.kind == "acm" and rtype == 0x21 and index == self.itf:
            if request == 0x20:
                baud, stop, parity, bits = struct.unpack("<IBBB", data)
                return self._set(baud=baud, format=(bits, parity, stop))
            if request == 0x22:
                return self._set(lines=value & 3)
        if self.kind == "pl2303":
            if (rtype, request) == (0x21, 0x20):
                baud, stop, parity, bits = struct.unpack("<IBBB", data)
                return self._set(baud=baud, format=(bits, parity, stop))
            if (rtype, request) == (0x21, 0x22):
                return self._set(lines=value & 3)
            if rtype in (0x40, 0xC0):
                return 0, bytes(length) if rtype == 0xC0 else b""
        if self.kind == "ftdi" and rtype == 0x40:
            if request == 3:  # 3 MHz clock, divisor with fraction
                fraction = (0, 4, 2, 1, 3, 5, 6, 7)[(value >> 14) | ((index & 1) << 2)]
                return self._set(baud=round(3000000 / ((value & 0x3FFF) + fraction / 8)))
            if request == 4:
                return self._set(format=(value & 0xFF, (value >> 8) & 7, (value >> 11) & 3))
            if request == 1:
                return self._set(lines=value & 3)
            return 0, b""
        if self.kind == "cp210x" and rtype == 0x41:
            if request == 0x1E:
                return self._set(baud=struct.unpack("<I", data)[0])
            if request == 3:
                return self._set(format=(value >> 8, (value >> 4) & 15, value & 15))
            if request == 7:
                return self._set(lines=value & 3)
            return 0, b""
        if self.kind == "ch34x":
            if (rtype, request) == (0xC0, 0x5F):
                return 0, b"\x31\x00"[:length]
            if (rtype, request) == (0x40, 0x9A) and value == 0x1312:
                clock = (11719, 93750, 750000, 6000000)[index & 3]
                return self._set(baud=round(clock / (256 - (index >> 8))))
            if (rtype, request) == (0x40, 0x9A) and value == 0x2518:
                parity = {0x00: 0, 0x08: 1, 0x18: 2, 0x28: 3, 0x38: 4}[index & 0x38]
                return self._set(format=((index & 3) + 5, parity, 2 if index & 4 else 0))
            if (rtype, request) == (0x40, 0xA4):
                return self._set(lines=((~value >> 5) & 1) | ((~value >> 5) & 2))
            if rtype == 0x40:
                return 0, b""
        return None

    # data for IN request, None: nothing to send
    def data_in(self, length):
        if not self.queue:
            return None
        if self.kind == "ftdi":
            length = min(length, 64) - 2
        part = bytes(self.queue[:length])
        del self.queue[:length]
        return (b"\x01\x60" if self.kind == "ftdi" else b"") + part

    def data_out(self, data):
        self.received += data
        if self.echo:
            self.queue += data


# HID interface, protocol: 0 none, 1 boot keyboard, 2 boot mouse
class HidInterface:
    def __init__(self, report_descriptor, protocol=0, packet=8, descriptor_available=True):
        self.report_descriptor, self.protocol, self.packet = report_descriptor, protocol, packet
        self.descriptor_available = descriptor_available
        self.leds = None
        self.boot = False
        self.queue = []

    def open(self, itf, ep):
        self.itf, self.ep = itf, ep
        self.leds, self.boot, self.queue = None, False, []

    def interfaces(self):
        return 1

    def descriptors(self, _bulk):
        return (struct.pack("<BBBBBBBBB", 9, 4, self.itf, 0, 1, 3, 1 if self.protocol else 0, self.protocol, 0) +
                struct.pack("<BBHBBBH", 9, 0x21, 0x0111, 0, 1, 0x22, len(self.report_descriptor)) +
                struct.pack("<BBBBHB", 7, 5, 0x80 | self.ep, 3, self.packet, 10))

    def request(self, rtype, request, value, index, length, data):
        if index != self.itf:
            return None
        if (rtype, request, value) == (0x81, 6, 0x2200):
            return (0, self.report_descriptor[:length]) if self.descriptor_available else (EPIPE, b"")
        if (rtype, request) == (0x21, 0x0A):  # SET_IDLE: optional
            return EPIPE, b""
        if (rtype, request) == (0x21, 0x0B):
            self.boot = value == 0
            return 0, b""
        if (rtype, request) == (0x21, 0x09) and value >> 8 == 2:
            self.leds = data
            return 0, b""
        return None

    def data_in(self, _length):
        return self.queue.pop(0) if self.queue else None

    def data_out(self, _data):
        pass


# gamepad with Xbox 360 protocol, reports are sent after the start request
class XboxPad:
    def __init__(self):
        self.started = False
        self.commands = []
        self.queue = []

    def open(self, itf, ep):
        self.itf, self.ep = itf, ep
        self.started, self.commands, self.queue = False, [], []

    def interfaces(self):
        return 2

    def descriptors(self, _bulk):
        def endpoint(ep, interval):
            return struct.pack("<BBBBHB", 7, 5, ep, 3, 32, interval)

        return (struct.pack("<BBBBBBBBB", 9, 4, self.itf, 0, 2, 0xFF, 0x5D, 1, 0) +
                bytes.fromhex("1121000101258114000000001302080000") +
                endpoint(0x80 | self.ep, 4) + endpoint(self.ep, 8) +
                struct.pack("<BBBBBBBBB", 9, 4, self.itf + 1, 0, 1, 0xFF, 0x5D, 2, 0) +  # chatpad
                bytes.fromhex("092100010122820700") + endpoint(0x80 | (self.ep + 1), 16))

    def request(self, rtype, request, value, index, length, _data):
        if (rtype, request, value, index) == (0xC1, 1, 0x0100, 0):
            self.started = True
            return 0, bytes(length)
        return None

    def data_in(self, _length):
        return self.queue.pop(0) if self.queue and self.started else None

    def data_out(self, data):
        self.commands.append(data)


class UsbipFunctions(UsbipDevice):
    def __init__(self, functions, strings=("dnx RTOS", "Test device", "1"), **args):
        super().__init__([], strings=strings, **args)
        self.functions = functions

    def _connected(self):
        self.hung = False
        itf, ep = 0, 1
        for f in self.functions:
            f.open(itf, ep)
            itf += f.interfaces()
            ep += 2

    def _interfaces(self, bulk):
        itf, ep, body = 0, 1, b""
        for f in self.functions:
            f.itf, f.ep = itf, ep
            body += f.descriptors(bulk)
            itf += f.interfaces()
            ep += 2
        return itf, body

    def _class_request(self, rtype, request, value, index, length, data):
        for f in self.functions:
            result = f.request(rtype, request, value, index, length, data)
            if result is not None:
                return result
        self.errors.append("request %02X %02X value %04X index %04X" % (rtype, request, value, index))
        return EPIPE, b""

    def _transfer(self, ep, is_in, length, data):
        for f in self.functions:
            if f.ep == ep:
                if is_in:
                    reply = f.data_in(length)
                    return None if reply is None else (0, reply)
                f.data_out(data)
                self._send_pending(f)
                return 0, b""
        return None  # notifications

    def _send_pending(self, f):
        with self.send_lock:
            requests = self.pending.get(f.ep, [])
            while requests:
                reply = f.data_in(requests[0][1])
                if reply is None:
                    break
                self._reply(self.sock, requests.pop(0)[0], 0, len(reply), reply)

    # report of HID interface, data of serial port
    def send(self, function, *data):
        with self.send_lock:
            for d in data:
                if isinstance(function.queue, list):
                    function.queue.append(bytes(d))
                else:
                    function.queue += d
            self._send_pending(function)


# hub (high speed, single TT), also connected to other hub. Devices are not started: they are connected by plug().
# The bus is handled by the root hub: addresses of devices are in bits 8..15 of the device ID (see usbh_lld.c).
class UsbipHub(UsbipDevice):
    DEVICE_CLASS = 9

    CONNECTION, ENABLE, RESET, POWER, LOW_SPEED, HIGH_SPEED = 0x0001, 0x0002, 0x0010, 0x0100, 0x0200, 0x0400

    def __init__(self, ports=4, strings=("", "Hub", ""), **args):
        super().__init__([], vid=0x1A40, pid=0x0101, strings=strings, **args)
        self.root = self
        self.devices = [None] * ports
        self.status = [0] * ports
        self.change = [0] * ports
        self.bus = {}        # address -> device
        self.default = None  # device with address 0

    # connect device to the port (1..), disconnect it
    def plug(self, port, dev):
        with self.send_lock:
            self.devices[port - 1] = dev
            if self.status[port - 1] & self.POWER:
                self._plugged(port - 1)
                self._notify()

    def unplug(self, port):
        with self.send_lock:
            dev, self.devices[port - 1] = self.devices[port - 1], None
            if dev:
                self._removed(dev)
                self.status[port - 1] = self.POWER
                self.change[port - 1] |= self.CONNECTION
                self._notify()

    def _disconnected(self, dev):
        if dev in self.devices:
            self.unplug(self.devices.index(dev) + 1)
        for d in self.devices:
            if isinstance(d, UsbipHub):
                d._disconnected(dev)

    def _plugged(self, i):
        dev = self.devices[i]
        dev.sock, dev.send_lock = self.root.sock, self.root.send_lock
        if isinstance(dev, UsbipHub):
            dev.root = self.root
        self.status[i] = self.POWER | self.CONNECTION
        self.status[i] |= {"low": self.LOW_SPEED, "full": 0, "high": self.HIGH_SPEED}[dev.speed]
        self.change[i] |= self.CONNECTION
        dev.started = time.time() + dev.start_time
        dev.bad_answers = dev.bad_descriptors

    # device (and devices of the hub) is not available
    def _removed(self, dev):
        root = self.root
        if isinstance(dev, UsbipHub):
            for d in dev.devices:
                if d:
                    self._removed(d)
        root.bus = {addr: d for addr, d in root.bus.items() if d is not dev}
        if root.default is dev:
            root.default = None

    def _connected(self):
        self.hung = False
        if self.root is self:
            self.bus, self.default = {}, self
        self.status = [0] * len(self.devices)
        self.change = [0] * len(self.devices)

    def _find(self, devid):
        if devid & ~0xFF00 != self.DEVID:
            self.errors.append("device ID %08X" % devid)
        addr = (devid >> 8) & 0xFF
        return self.default if addr == 0 else self.bus.get(addr)

    def _unlink(self, seq):
        super()._unlink(seq)
        for dev in self.devices:
            if dev:
                dev._unlink(seq)

    # status change endpoint: bit for each port
    def _changes(self):
        mask = sum(2 << i for i, c in enumerate(self.change) if c)
        return bytes((mask,)) if mask else None

    def _notify(self):
        changes, requests = self._changes(), self.pending.get(1, [])
        if changes and requests:
            self._reply(self.sock, requests.pop(0)[0], 0, 1, changes)

    def _transfer(self, _ep, _is_in, _length, _data):
        changes = self._changes()
        return (0, changes) if changes else None

    def _descriptor(self, dtype, index):
        desc = super()._descriptor(dtype, index)
        return desc[:4] + bytes((9, 0, 1)) + desc[7:] if dtype == 1 else desc

    def _interfaces(self, _bulk):
        return 1, struct.pack("<BBBBBBBBB", 9, 4, 0, 0, 1, 9, 0, 0, 0) + struct.pack("<BBBBHB", 7, 5, 0x81, 3, 1, 12)

    def _class_request(self, rtype, request, value, index, length, _data):
        if (rtype, request, value >> 8) == (0xA0, 6, 0x29):
            return 0, bytes((9, 0x29, len(self.devices), 0, 0, 50, 100, 0, 0xFF))[:length]
        if (rtype, request) == (0xA0, 0):
            return 0, bytes(4)
        i = (index & 0xFF) - 1
        if rtype not in (0xA3, 0x23) or not 0 <= i < len(self.devices):
            return EPIPE, b""
        if (rtype, request) == (0xA3, 0):
            return 0, struct.pack("<HH", self.status[i], self.change[i])
        if request == 3:  # SET_FEATURE
            if value == 8 and not self.status[i] & self.POWER:
                self.status[i] = self.POWER
                if self.devices[i]:
                    self._plugged(i)
            elif value == 4 and self.devices[i]:
                dev = self.devices[i]
                self._removed(dev)
                dev._attached()
                self.root.default = dev
                self.status[i] |= self.ENABLE
                self.change[i] |= self.RESET
            self._notify()
            return 0, b""
        if request == 1:  # CLEAR_FEATURE
            if value == 1:
                self.status[i] &= ~self.ENABLE
                if self.devices[i]:
                    self._removed(self.devices[i])
            elif value >= 16:
                self.change[i] &= ~(1 << (value - 16))
            return 0, b""
        return EPIPE, b""

    def _set_address(self, dev, setup):
        if setup[:2] != bytes((0, 5)):
            return False
        if dev is not self.default:
            self.errors.append("SET_ADDRESS of device with address")
        self._removed(dev)
        self.bus[setup[2]] = dev
        return True

    def stop(self):
        super().stop()
        for i, dev in enumerate(self.devices):
            if dev:
                self._removed(dev)
