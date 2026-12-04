#!/usr/bin/env python3
"""
Boots SIXTYFOUR OS in a headless QEMU, optionally types keys, and saves screenshots.

    python tools/qemu-test.py
    python tools/qemu-test.py --keys "shift-p shift-r shift-i shift-n shift-t ret"
    python tools/qemu-test.py --shots 2 --gap 0.5      # e.g. to see the cursor blink

Keys use QEMU's sendkey names: a-z, 0-9, spc, ret, backspace, esc, up, down,
left, right, shift-<key>, ...; NAME@MS holds a key down for MS milliseconds.
Screenshots go to build/test/shot<N>.png.
Build first (build.ps1); this script only boots build/esp.
Exit code 0 when all screenshots were taken.
"""
import argparse
import os
import shutil
import socket
import struct
import subprocess
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def find_qemu():
    exe = os.environ.get('QEMU') or shutil.which('qemu-system-x86_64') \
        or r'C:\Program Files\qemu\qemu-system-x86_64.exe'
    if not os.path.isfile(exe):
        sys.exit('qemu-system-x86_64 not found (set QEMU to its path)')
    firmware = os.path.join(os.path.dirname(exe), 'share', 'edk2-x86_64-code.fd')
    if not os.path.isfile(firmware):
        sys.exit('UEFI firmware not found: ' + firmware)
    return exe, firmware


def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def connect(port, timeout):
    deadline = time.time() + timeout
    while True:
        try:
            return socket.create_connection(('127.0.0.1', port))
        except OSError:
            if time.time() > deadline:
                raise
            time.sleep(0.2)


def monitor(sock, command, pause=0.15):
    sock.sendall((command + '\n').encode())
    time.sleep(pause)


def ppm_to_png(ppm_path, png_path):
    data = open(ppm_path, 'rb').read()
    magic, size, _maxval, pixels = data.split(b'\n', 3)
    assert magic == b'P6', 'unexpected screendump format'
    width, height = map(int, size.split())
    stride = width * 3
    raw = b''.join(b'\0' + pixels[y * stride:(y + 1) * stride] for y in range(height))

    def chunk(kind, body):
        return (struct.pack('>I', len(body)) + kind + body
                + struct.pack('>I', zlib.crc32(kind + body) & 0xFFFFFFFF))

    with open(png_path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n'
                + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw))
                + chunk(b'IEND', b''))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--keys', default='', help='space-separated QEMU sendkey names')
    ap.add_argument('--boot-wait', type=float, default=10, help='seconds to wait for boot')
    ap.add_argument('--shots', type=int, default=1, help='number of screenshots')
    ap.add_argument('--gap', type=float, default=0.5, help='seconds between screenshots')
    ap.add_argument('--out', default=os.path.join(ROOT, 'build', 'test'))
    ap.add_argument('--memory', default='256M', help='guest RAM, e.g. 256M or 8G')
    ap.add_argument('--qemu-args', default='',
                    help='extra QEMU arguments, e.g. "-device qemu-xhci"')
    args = ap.parse_args()

    esp = os.path.join(ROOT, 'build', 'esp')
    if not os.path.isfile(os.path.join(esp, 'EFI', 'BOOT', 'BOOTX64.EFI')):
        sys.exit('build/esp/EFI/BOOT/BOOTX64.EFI not found: run build.ps1 first')
    os.makedirs(args.out, exist_ok=True)

    qemu, firmware = find_qemu()
    port = free_port()
    proc = subprocess.Popen([
        qemu, '-machine', 'q35', '-m', args.memory, '-net', 'none', '-display', 'none',
        '-drive', 'if=pflash,format=raw,readonly=on,file=' + firmware,
        '-drive', 'format=raw,file=fat:rw:' + esp.replace('\\', '/'),
        '-monitor', 'tcp:127.0.0.1:%d,server,nowait' % port,
    ] + args.qemu_args.split(), stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)

    pngs = []
    try:
        sock = connect(port, timeout=10)
        time.sleep(args.boot_wait)
        for key in args.keys.split():
            # NAME@MS holds the key down for MS milliseconds (for key repeat).
            name, _, hold = key.partition('@')
            monitor(sock, 'sendkey ' + name + (' ' + hold if hold else ''))
            if hold:
                time.sleep(int(hold) / 1000)
        time.sleep(1)
        for i in range(args.shots):
            ppm = os.path.join(args.out, 'shot%d.ppm' % i)
            monitor(sock, 'screendump ' + ppm.replace('\\', '/'), pause=args.gap)
        time.sleep(1.5)     # let the last screendump finish writing
        monitor(sock, 'quit', pause=0.5)
        sock.close()
        proc.wait(timeout=10)
    finally:
        if proc.poll() is None:
            proc.kill()

    for i in range(args.shots):
        ppm = os.path.join(args.out, 'shot%d.ppm' % i)
        png = ppm[:-4] + '.png'
        ppm_to_png(ppm, png)
        os.remove(ppm)
        pngs.append(png)
    print('\n'.join(pngs))


if __name__ == '__main__':
    main()
