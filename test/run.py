#!/usr/bin/env python3
"""Boot out/SNOW_EFI.fd on the QEMU snow-stub machine the way U-Boot would.

usage: run.py QEMU_BINARY [--secs N] [--usb disk.img] [--keys STRING]
Writes out/serial.log and out/screen.png (the GOP framebuffer).
"""
import argparse, os, socket, struct, subprocess, tempfile, time, zlib

p = argparse.ArgumentParser()
p.add_argument('qemu')
p.add_argument('--secs', type=float, default=30)
p.add_argument('--usb')
p.add_argument('--keys', action='append', default=[], help='"delay:text" sent on serial; \\r, \\x1b allowed')
a = p.parse_args()
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'out')
tmp = tempfile.mkdtemp()

# r2 = device tree, then jump to the firmware: what bootm does.
stub = struct.pack('<4I', 0xE59F2000, 0xE59FF000, 0x5F000000, 0x40200000)
open(f'{tmp}/stub.bin', 'wb').write(stub)

cmd = [a.qemu, '-M', 'snow-stub', '-display', 'none',
       '-chardev', f'socket,id=s,path={tmp}/serial,server=on,wait=off', '-serial', 'chardev:s',
       '-monitor', f'unix:{tmp}/mon,server=on,wait=off',
       '-device', f'loader,file={tmp}/stub.bin,addr=0x40000000,force-raw=on',
       '-device', f'loader,file={out}/SNOW_EFI.fd,addr=0x40200000,force-raw=on',
       '-device', f'loader,file={out}/exynos5250-snow.dtb,addr=0x5f000000,force-raw=on',
       '-device', 'loader,addr=0x40000000,cpu-num=0', '-S']
if a.usb:
    cmd += ['-drive', f'if=none,id=d,format=raw,file={a.usb}', '-device', 'usb-storage,drive=d']
q = subprocess.Popen(cmd)

def connect(path):
    for _ in range(100):
        try:
            s = socket.socket(socket.AF_UNIX)
            s.connect(path)
            return s
        except OSError:
            time.sleep(0.1)
    raise SystemExit('qemu did not start')

ser, mon = connect(f'{tmp}/serial'), connect(f'{tmp}/mon')
ser.setblocking(False)
mon.sendall(b'cont\n')
log = bytearray()
start = time.time()
keys = sorted((float(k.split(':', 1)[0]), k.split(':', 1)[1].encode().decode('unicode_escape').encode('latin1')) for k in a.keys)
while time.time() - start < a.secs and q.poll() is None:
    if keys and time.time() - start >= keys[0][0]:
        for byte in keys.pop(0)[1]:
            ser.send(bytes([byte]))
            time.sleep(0.02)
    try:
        log += ser.recv(65536)
    except BlockingIOError:
        time.sleep(0.02)
open(f'{out}/serial.log', 'wb').write(log)
mon.sendall(f'pmemsave 0x41000000 {1366 * 768 * 4} "{tmp}/fb"\n'.encode())
time.sleep(1.5)
mon.sendall(b'quit\n')
q.wait(10)

raw = open(f'{tmp}/fb', 'rb').read()
w, h = 1366, 768
rows = bytearray()
for y in range(h):
    line = raw[y * w * 4:(y + 1) * w * 4]
    rgb = bytearray(w * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = line[2::4], line[1::4], line[0::4]
    rows += b'\0' + rgb
chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
open(f'{out}/screen.png', 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                                     + chunk(b'IDAT', zlib.compress(bytes(rows))) + chunk(b'IEND', b''))
