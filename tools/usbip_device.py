"""
@file    usbip_device.py

@author  Daniel Zorychta

@brief   USB device for tests of the USBH driver in the simulator (option
         --usbip-attach).

         UsbipDevice is a minimal server of the USB/IP protocol with one device:
         mass storage (bulk-only transport, SCSI commands) on data in memory.
         Class works in own threads, the device is connected when the server is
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

EPIPE = -32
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
                 speed="high"):
        self.luns = luns
        self.vid, self.pid, self.strings, self.speed = vid, pid, strings, speed
        self.faults = []  # [(command, kind, count)]
        self.log = []     # executed commands (operation codes)
        self.connections = 0
        self.resets = 0   # bulk-only resets
        self.errors = []  # protocol errors of the host
        self.lock = threading.Lock()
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
            return struct.pack("<BBHBBBBHHHBBBB", 18, 1, 0x0200, 0, 0, 0, 64, self.vid, self.pid, 0x0100,
                               *(i + 1 if s else 0 for i, s in enumerate(self.strings)), 1)
        if dtype == 2:
            body = struct.pack("<BBBBBBBBB", 9, 4, 0, 0, 2, 8, 6, 0x50, 0)
            body += struct.pack("<BBBBHB", 7, 5, 0x81, 2, bulk, 0) + struct.pack("<BBBBHB", 7, 5, 0x02, 2, bulk, 0)
            return struct.pack("<BBHBBBBB", 9, 2, 9 + len(body), 1, 1, 0, 0x80, 100) + body
        if dtype == 3:
            if index == 0:
                return bytes((4, 3, 9, 4))
            if index <= len(self.strings) and self.strings[index - 1]:
                text = self.strings[index - 1].encode("utf-16-le")
                return bytes((2 + len(text), 3)) + text
        return None

    # control request: (status, data)
    def _control(self, setup, _data):
        rtype, request, value, index, length = struct.unpack("<BBHHH", setup)
        if (rtype, request) == (0x80, 6):
            desc = self._descriptor(value >> 8, value & 0xFF)
            return (0, desc[:length]) if desc else (EPIPE, b"")
        if (rtype, request) == (0x00, 9):
            return 0, b""
        if (rtype, request) == (0x00, 5):
            self.errors.append("SET_ADDRESS sent to USB/IP server")
            return EPIPE, b""
        if (rtype, request) == (0x02, 1):
            self.stalled.discard(index)
            return 0, b""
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

    # transfer of bulk endpoint: (status, data), None: no response
    def _bulk(self, is_in, length, data):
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
                if self.kind == "disconnect":
                    raise OSError("disconnect")
                if self.csw[12] == 0:
                    self.lun.data[self.pos:self.pos + self.length] = self.received
                self.stage = "csw"
            return 0, b""

        if 0x81 in self.stalled:
            return EPIPE, b""
        if self.stage == "in":
            if self.kind == "disconnect":
                raise OSError("disconnect")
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

    def _session(self, sock):
        _, code, _ = struct.unpack(">HHI", self._recv(sock, 8))
        busid = self._recv(sock, 32).rstrip(b"\0")
        if code != 0x8003 or busid != b"1-1":
            sock.sendall(struct.pack(">HHI", 0x0111, 3, 1))
            return

        self.connections += 1
        self.stalled = set()
        self.hung = False
        self._bot_reset()
        for lun in self.luns:
            lun.sense = NO_SENSE
            lun.attention = MEDIUM_CHANGED if lun.data is not None else None

        sock.sendall(struct.pack(">HHI", 0x0111, 3, 0) +
                     struct.pack(">256s32sIIIHHHBBBBBB", b"/sys/devices/test", b"1-1", 1, 7,
                                 {"low": 1, "full": 2, "high": 3}[self.speed], self.vid, self.pid, 0x100, 0, 0, 0, 0,
                                 1, 1))

        while True:
            hdr = self._recv(sock, 48)
            cmd, seq, devid, is_in, ep, _, length = struct.unpack(">IIIIIII", hdr[:28])
            if devid != 0x00010007:
                self.errors.append("device ID %08X" % devid)
            if cmd == 2:
                sock.sendall(struct.pack(">IIIIIi24x", 4, seq, 0, 0, 0, ECONNRESET))
                continue
            data = b"" if is_in else self._recv(sock, length)
            result = self._control(hdr[40:48], data) if ep == 0 else self._bulk(bool(is_in), length, data)
            if result is None:
                continue
            status, reply = result
            count = len(reply) if is_in else (length if status == 0 else 0)
            sock.sendall(struct.pack(">IIIIIiI20x", 3, seq, 0, 0, 0, status, count) + reply)
