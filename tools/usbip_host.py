"""
@file    usbip_host.py

@author  Daniel Zorychta

@brief   USB host for tests of the USBD driver in the simulator (option --usbip).

         The class is a minimal client of the USB/IP protocol which works without
         kernel modules (vhci-hcd) and root permissions: it attaches the device
         and executes control, bulk and interrupt transfers. Class MscHost sends
         SCSI commands to the mass storage (bulk-only transport).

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

EPIPE = -32
ECONNRESET = -104

SPEED = {2: "full", 3: "high"}


class UsbError(Exception):
    def __init__(self, text, status=0):
        super().__init__(text)
        self.status = status


class UsbipHost:
    def __init__(self, port, address="127.0.0.1", timeout=5.0):
        self.address = (address, port)
        self.timeout = timeout
        self.sock = None
        self.seq = 0
        self.pending = {}  # sequence number: (endpoint, IN, length)
        self.done = {}     # sequence number: (status, data)

    # list of devices: [(bus ID, speed, VID, PID, interface classes)]
    def devices(self):
        s = socket.create_connection(self.address, self.timeout)
        with s:
            s.sendall(struct.pack(">HHI", 0x0111, 0x8005, 0))
            _, code, status, count = struct.unpack(">HHII", self._recv(12, s))
            if code != 0x0005 or status:
                raise UsbError("incorrect answer of device list")
            result = []
            for _ in range(count):
                info = self._device(self._recv(312, s))
                classes = [self._recv(4, s)[0] for _ in range(info["interfaces"])]
                result.append((info["busid"], info["speed"], info["vid"], info["pid"], classes))
            return result

    def attach(self, busid="1-1"):
        self.sock = socket.create_connection(self.address, self.timeout)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.sock.sendall(struct.pack(">HHI32s", 0x0111, 0x8003, 0, busid.encode()))
        _, code, status = struct.unpack(">HHI", self._recv(8))
        if code != 0x0003 or status:
            self.close()
            raise UsbError("device not attached")
        return self._device(self._recv(312))

    def close(self):
        if self.sock:
            self.sock.close()
            self.sock = None
        self.pending = {}
        self.done = {}

    @staticmethod
    def _device(data):
        speed, vid, pid = struct.unpack(">IHH", data[296:304])
        return {"busid": data[256:288].rstrip(b"\0").decode(), "speed": SPEED.get(speed, speed), "vid": vid,
                "pid": pid, "interfaces": data[311]}

    def _recv(self, size, sock=None):
        data = b""
        while len(data) < size:
            part = (sock or self.sock).recv(size - len(data))
            if not part:
                raise UsbError("connection closed")
            data += part
        return data

    # start transfer, returns its number
    def submit(self, ep, is_in, length, data=b"", setup=bytes(8)):
        self.seq += 1
        self.pending[self.seq] = (ep, is_in, length)
        self.sock.sendall(struct.pack(">IIIIIIIIII8s", 1, self.seq, 0x00010001, int(is_in), ep, 0, length, 0, 0, 0,
                                      setup) + data)
        return self.seq

    # wait for the end of transfer: (status, data or number of sent bytes)
    def wait(self, seq, timeout=None):
        self.sock.settimeout(timeout or self.timeout)
        while seq not in self.done:
            hdr = self._recv(48)
            cmd, num, _, _, _, status, length = struct.unpack(">IIIIIiI", hdr[:28])
            if cmd == 3:
                _, is_in, _ = self.pending.pop(num)
                self.done[num] = (status, self._recv(length) if is_in else length)
            elif cmd == 4:
                self.done[num] = (status, b"")
        return self.done.pop(seq)

    # cancel transfer
    def cancel(self, seq):
        self.seq += 1
        num = self.seq
        self.sock.sendall(struct.pack(">IIIII24s4x", 2, num, 0x00010001, 0, 0, struct.pack(">I", seq)))
        status, _ = self.wait(num)
        if status == ECONNRESET:
            self.pending.pop(seq, None)
        return status

    def control(self, request_type, request, value=0, index=0, length=0, data=b""):
        is_in = bool(request_type & 0x80)
        size = length if is_in else len(data)
        setup = struct.pack("<BBHHH", request_type, request, value, index, size)
        status, result = self.wait(self.submit(0, is_in, size, data, setup))
        if status:
            raise UsbError("control request %02X %02X: status %d" % (request_type, request, status), status)
        return result

    def descriptor(self, dtype, index=0, length=255, lang=0):
        return self.control(0x80, 6, (dtype << 8) | index, lang, length)

    def string(self, index):
        return self.descriptor(3, index, 255, 0x0409)[2:].decode("utf-16-le")

    def set_configuration(self, value=1):
        self.control(0x00, 9, value)

    def write(self, ep, data, timeout=None):
        status, count = self.wait(self.submit(ep, False, len(data), data), timeout)
        if status or count != len(data):
            raise UsbError("endpoint %u OUT: status %d, %u of %u bytes" % (ep, status, count, len(data)), status)

    # clear STALL of endpoint (address with direction bit)
    def clear_halt(self, ep_addr):
        self.control(0x02, 1, 0, ep_addr)

    def read(self, ep, length, timeout=None):
        seq = self.submit(ep, True, length)
        try:
            status, data = self.wait(seq, timeout)
        except socket.timeout:
            self.sock.settimeout(self.timeout)
            self.cancel(seq)
            raise UsbError("endpoint %u IN: timeout" % ep) from None
        if status:
            raise UsbError("endpoint %u IN: status %d" % (ep, status), status)
        return data


# mass storage (bulk-only transport, SCSI commands), endpoints are numbers without direction bit
class MscHost:
    def __init__(self, host, ep_out, ep_in, itf=0):
        self.host, self.ep_out, self.ep_in, self.itf = host, ep_out, ep_in, itf
        self.tag = 0

    def max_lun(self):
        return self.host.control(0xA1, 0xFE, 0, self.itf, 1)[0]

    # command: (status of CSW, data), data stage stalled by the device is finished by clear halt
    def command(self, lun, cdb, length=0, data_in=True, data=b"", timeout=None):
        self.tag += 1
        if not data_in:
            length = len(data)
        cbw = struct.pack("<IIIBBB", 0x43425355, self.tag, length, 0x80 if data_in else 0, lun, len(cdb))
        self.host.write(self.ep_out, cbw + cdb.ljust(16, b"\0"), timeout)
        result = b""
        if length:
            try:
                if data_in:
                    result = self.host.read(self.ep_in, length, timeout)
                else:
                    self.host.write(self.ep_out, data, timeout)
            except UsbError as e:
                if e.status != EPIPE:
                    raise
                self.host.clear_halt((0x80 | self.ep_in) if data_in else self.ep_out)
        try:
            csw = self.host.read(self.ep_in, 13, timeout)
        except UsbError as e:
            if e.status != EPIPE:
                raise
            self.host.clear_halt(0x80 | self.ep_in)
            csw = self.host.read(self.ep_in, 13, timeout)
        sig, tag, _, status = struct.unpack("<IIIB", csw)
        if sig != 0x53425355 or tag != self.tag:
            raise UsbError("incorrect status of command %02X" % cdb[0])
        return status, result

    def sense(self, lun):
        _, data = self.command(lun, bytes((0x03, 0, 0, 0, 18, 0)), 18)
        return data[2] & 0x0F, data[12], data[13]

    def test_unit_ready(self, lun):
        return self.command(lun, bytes(6))[0] == 0

    def inquiry(self, lun):
        return self.command(lun, bytes((0x12, 0, 0, 0, 36, 0)), 36)[1]

    def capacity(self, lun):
        status, data = self.command(lun, bytes((0x25,)) + bytes(9), 8)
        if status:
            return None
        last, size = struct.unpack(">II", data)
        return last + 1, size

    def read10(self, lun, lba, blocks, block_size=512, timeout=None):
        cdb = struct.pack(">BBIBHB", 0x28, 0, lba, 0, blocks, 0)
        return self.command(lun, cdb, blocks * block_size, timeout=timeout)

    def write10(self, lun, lba, data, block_size=512, timeout=None):
        cdb = struct.pack(">BBIBHB", 0x2A, 0, lba, 0, len(data) // block_size, 0)
        return self.command(lun, cdb, data_in=False, data=data, timeout=timeout)[0]

    def eject(self, lun):
        return self.command(lun, bytes((0x1B, 0, 0, 0, 0x02, 0)))[0]


# descriptors of configuration: [(type, data)]
def split_descriptors(data):
    result = []
    while data:
        if data[0] < 2 or data[0] > len(data):
            raise UsbError("incorrect length of descriptor")
        result.append((data[1], data[:data[0]]))
        data = data[data[0]:]
    return result
