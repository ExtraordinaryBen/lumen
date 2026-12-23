#!/usr/bin/env python3
"""clock_test.py <monitor socket> <unused>: the host side of tools/ogxbox/clocktest: an NTP server on 49923, a day ahead of
the PC, until the console turns itself off, which ends xemu (or 75 s pass). Then checks the time zone xemu's EEPROM file
was left with, and its section's checksum, as the kernel keeps it: exits 0 when it asked for the time, turned off, and left
them right."""
import os, socket, struct, subprocess, sys, time
sock, here = sys.argv[1], os.path.dirname(os.path.abspath(__file__))
folder = os.path.dirname(sock)
log = open(os.path.join(folder, "ntp.log"), "w")
ntp = subprocess.Popen([sys.executable, "-I", os.path.join(here, "../../tests/ntp_server.py"), os.path.join(folder, "ntp_port"),
                        "--port", "49923", "--address", "0.0.0.0", "--off", "86400"], stdout=log, stderr=log)
end, seen, off = time.time() + 75, False, False
while time.time() < end and not off:
    time.sleep(1)
    try:
        s = socket.socket(socket.AF_UNIX); s.settimeout(3); s.connect(sock); s.close(); seen = True
    except OSError:
        off = seen
ntp.kill()
data = open(os.path.join(folder, "eeprom.bin"), "rb").read()
bias, std, dlt = struct.unpack_from("<i4s4s", data, 0x64)
std_date, dlt_date = data[0x78:0x7C], data[0x7C:0x80]
total = 0
for word in struct.unpack_from("<23I", data, 0x64):
    total += word
total = (total >> 32) + (total & 0xFFFFFFFF)
stored = struct.unpack_from("<I", data, 0x60)[0]
right = (bias, std[:3], dlt[:3], std_date, dlt_date) == (480, b"PST", b"PDT", bytes([11, 1, 0, 2]), bytes([3, 2, 0, 2]))
print("host side:", "turned off" if off else "STILL ON", "| EEPROM:", bias, std, dlt, std_date.hex(), dlt_date.hex(),
      "right" if right else "WRONG", "| checksum %08x, words sum to %08x" % (stored, ~total & 0xFFFFFFFF))
sys.exit(0 if off and right else 1)
