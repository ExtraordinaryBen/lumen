#!/usr/bin/env python3
"""xemu-where.py <mon.sock> <main.exe> [main.map]

Asks a running xemu (started with -monitor unix:<mon.sock>,server,nowait) where the guest CPU is.
If it is parked in nxdk's assert halt (cli; hlt), decodes the failed assertion's expression,
function, file and line from the stack frame, using string data from the PE image.
If it is parked in a kernel bugcheck for an unhandled exception, recovers the faulting thread's
CPU context from the kernel stack and prints its call stack (needs the linker map for names).
"""
import subprocess
import re
import socket
import struct
import sys
import time


def pe_string(d, addr):
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    opt = struct.unpack_from("<H", d, pe + 20)[0]
    base = struct.unpack_from("<I", d, pe + 24 + 28)[0]
    rva = addr - base
    for i in range(nsec):
        o = pe + 24 + opt + i * 40
        vs, va, rs, rp = struct.unpack_from("<IIII", d, o + 8)
        if va <= rva < va + max(vs, rs):
            off = rp + rva - va
            return d[off:d.index(b"\0", off)][:200].decode(errors="replace")
    return "?"


def load_map(path):
    syms = []
    if not path:
        return syms
    on = False
    for line in open(path, errors="replace"):
        if "Publics by Value" in line:
            on = True
            continue
        m = on and re.match(r"\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s", line)
        if m:
            syms.append((int(m.group(2), 16), m.group(1)))
    syms.sort()
    return syms


def symbolize(syms, addr):
    import bisect
    if not syms:
        return "0x%x" % addr
    i = bisect.bisect_right([a for a, _ in syms], addr) - 1
    if i < 0:
        return "0x%x" % addr
    a, name = syms[i]
    try:
        name = subprocess.run(["llvm-cxxfilt", name], capture_output=True, text=True).stdout.strip() or name
    except OSError:
        pass
    return "0x%x %s+0x%x" % (addr, name[:110], addr - a)


def main():
    sock, exe = sys.argv[1], sys.argv[2]
    syms = load_map(sys.argv[3] if len(sys.argv) > 3 else None)
    d = open(exe, "rb").read()
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(5)
    s.connect(sock)
    time.sleep(0.5)
    s.recv(4096)

    def cmd(c):
        s.sendall((c + "\n").encode())
        buf = b""
        end = time.time() + 6
        while time.time() < end:
            try:
                buf += s.recv(65536)
            except socket.timeout:
                break
            if buf.rstrip().endswith(b"(qemu)") and len(buf) > len(c):
                time.sleep(0.2)
                s.settimeout(0.5)
                try:
                    buf += s.recv(65536)
                except socket.timeout:
                    pass
                s.settimeout(5)
                break
        return buf.decode(errors="replace")

    eips = set()
    for _ in range(4):
        r = cmd("info registers")
        eips.add(int(re.search(r"EIP=([0-9a-f]{8})", r).group(1), 16))
        time.sleep(0.5)
    reg = lambda n: int(re.search(n + r"=([0-9a-f]{8})", r).group(1), 16)
    ebp = reg("EBP")
    print("EIP samples:", ", ".join("%08x" % e for e in sorted(eips)), "| EBP %08x ESP %08x" % (ebp, reg("ESP")))
    if len(eips) != 1:
        print("EIP changes between samples: the guest is running (not halted)")
        return
    out = cmd("x/12wx 0x%x" % ebp)
    words = [int(w, 16) for w in re.findall(r"0x([0-9a-f]{8})", out.split(":", 1)[-1])]
    print("frame words:", [hex(w) for w in words])
    if len(words) >= 5 and words[2] == 0x1E:  # KMODE_EXCEPTION_NOT_HANDLED
        fault = words[4]
        print("BUGCHECK 0x1e: exception 0x%x at %s" % (words[3], symbolize(syms, fault)))
        esp = reg("ESP")
        dump = cmd("x/2048wx 0x%x" % esp)
        stack = []
        for line in dump.splitlines():
            m = re.match(r"([0-9a-f]{8}):((?:\s+0x[0-9a-f]{8})+)", line.strip().split("\x1b")[-1] if False else line.strip())
            if m:
                stack += [int(w, 16) for w in m.group(2).split()]
        for i in range(2, len(stack) - 4):
            if stack[i] == fault and stack[i + 1] == 0x8 and stack[i + 4] == 0x10:  # CONTEXT: Eip, SegCs, EFlags, Esp, SegSs
                eax, ebp_u, esp_u = stack[i - 2], stack[i - 1], stack[i + 3]
                print("fault context: EAX=%08x EBP=%08x ESP=%08x" % (eax, ebp_u, esp_u))
                fp = ebp_u
                for depth in range(24):
                    fr = cmd("x/2wx 0x%x" % fp)
                    ws = [int(w, 16) for w in re.findall(r"0x([0-9a-f]{8})", fr.split(":", 1)[-1])]
                    if len(ws) < 2 or not (0x10000 <= ws[1] < 0x800000):
                        break
                    print("  #%d %s" % (depth, symbolize(syms, ws[1])))
                    if ws[0] <= fp:
                        break
                    fp = ws[0]
                break
        else:
            print("could not find the fault CONTEXT on the kernel stack")
        return
    if len(words) >= 6 and 0x10000 <= words[1] < 0x800000:
        text = [pe_string(d, w) for w in words[2:5]]
        print("if this is an nxdk assert: expr=%r function=%r file=%r line=%d caller=0x%x" % (text[0], text[1], text[2], words[5], words[1]))


main()
