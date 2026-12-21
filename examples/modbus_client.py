"""Blocking Modbus client using the native codec. One outstanding request at a time."""
import modbus
import time
import socket

class ModbusError(Exception):
    pass

def _decode(pdu, function, quantity):
    if len(pdu) == 2 and pdu[0] == (function | 0x80):
        raise ModbusError("exception %d" % pdu[1])
    if len(pdu) < 2 or pdu[0] != function or len(pdu) != pdu[1] + 2:
        raise ModbusError("invalid response")
    if function in (3, 4):
        if pdu[1] != quantity * 2:
            raise ModbusError("wrong register count")
        return modbus.parse_registers(pdu)
    if pdu[1] != (quantity + 7) // 8:
        raise ModbusError("wrong bit count")
    return [bool(pdu[2 + i // 8] & (1 << (i % 8))) for i in range(quantity)]

class RTU:
    def __init__(self, uart, timeout_ms=1000, direction=None):
        self.uart = uart
        self.timeout = timeout_ms
        self.direction = direction  # optional RS485 DE/RE pin, high = transmit

    def _receive(self, size, start):
        buf = bytearray()
        while len(buf) < size:
            if time.ticks_diff(time.ticks_ms(), start) >= self.timeout:
                raise OSError("RTU timeout")
            if self.uart.any():
                part = self.uart.read(size - len(buf))
                if part:
                    buf.extend(part)
            else:
                time.sleep_ms(1)
        return buf

    def _exchange(self, frame):
        while self.uart.any():
            self.uart.read()
        if self.direction is not None:
            self.direction.value(1)
        try:
            if self.uart.write(frame) != len(frame):
                raise OSError("UART write failed")
            self.uart.flush()
        finally:
            if self.direction is not None:
                self.direction.value(0)
        start = time.ticks_ms()
        head = self._receive(2, start)
        f = head[1]
        if f & 0x80:
            frame = head + self._receive(3, start)
        elif f in (1, 2, 3, 4):
            count = self._receive(1, start)
            if count[0] > 250:
                raise ModbusError("invalid byte count")
            frame = head + count + self._receive(count[0] + 2, start)
        elif f in (5, 6):
            frame = head + self._receive(6, start)
        else:
            raise ModbusError("unexpected function")
        if not modbus.validate_rtu(frame):
            raise ModbusError("CRC mismatch")
        return frame[0], frame[1:-2]

    def read(self, unit, function, address, quantity):
        if not 1 <= unit <= 247:
            raise ValueError("invalid unit")
        frame = modbus.read_request(unit, function, address, quantity)
        u, pdu = self._exchange(frame)
        if u != unit:
            raise ModbusError("wrong unit")
        return _decode(pdu, function, quantity)

    def write(self, unit, function, address, value):
        if not 1 <= unit <= 247:
            raise ValueError("invalid unit")
        frame = modbus.write_single(unit, function, address, value)
        u, pdu = self._exchange(frame)
        if u != unit or pdu != frame[1:-2]:
            if len(pdu) == 2 and pdu[0] == (function | 0x80):
                raise ModbusError("exception %d" % pdu[1])
            raise ModbusError("write response mismatch")
        return True

class TCP:
    def __init__(self, host, port=502, timeout_ms=1000):
        self.sock = socket.socket()
        self.sock.settimeout(timeout_ms / 1000)
        self.sock.connect(socket.getaddrinfo(host, port, 0, socket.SOCK_STREAM)[0][-1])
        self.tid = 0

    def close(self):
        self.sock.close()

    def _exact(self, n):
        b = bytearray()
        while len(b) < n:
            part = self.sock.recv(n - len(b))
            if not part:
                raise OSError("connection closed")
            b.extend(part)
        return b

    def _exchange(self, unit, pdu):
        self.tid = (self.tid + 1) & 65535
        frame = modbus.tcp_mbap(self.tid, unit, pdu)
        offset = 0
        while offset < len(frame):
            sent = self.sock.send(frame[offset:])
            if not sent:
                raise OSError("socket write failed")
            offset += sent
        h = self._exact(7)
        length = (h[4] << 8) | h[5]
        if ((h[0] << 8) | h[1]) != self.tid or h[2] or h[3] or h[6] != unit or not 2 <= length <= 254:
            raise ModbusError("invalid MBAP")
        return self._exact(length - 1)

    def read(self, unit, function, address, quantity):
        pdu = modbus.read_request(unit, function, address, quantity)[1:-2]
        return _decode(self._exchange(unit, pdu), function, quantity)

    def write(self, unit, function, address, value):
        pdu = modbus.write_single(unit, function, address, value)[1:-2]
        response = self._exchange(unit, pdu)
        if len(response) == 2 and response[0] == (function | 0x80):
            raise ModbusError("exception %d" % response[1])
        if response != pdu:
            raise ModbusError("write response mismatch")
        return True
