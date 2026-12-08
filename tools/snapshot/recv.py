# Capture snapshot dumps from the ESP log into .rgba files (RGBA8888).
# Usage: recv.py OUT_DIR SECONDS [PORT]   (stops early at "SNAPS DONE")
# Also writes OUT_DIR/log.txt with the other log lines.
import serial, sys, time, re, base64, os, struct
out = sys.argv[1]; secs = float(sys.argv[2])
os.makedirs(out, exist_ok=True)
s = serial.Serial(); s.port = sys.argv[3] if len(sys.argv) > 3 else '/dev/ttyACM1'
s.baudrate = 115200; s.timeout = 0.2
s.dtr = False; s.rts = False; s.open()
ansi = re.compile(r'\x1b\[[0-9;]*m')
rx_begin = re.compile(r'\[snap:\d+\]: BEGIN (\S+) (\d+) (\d+) (\d)$')
rx_data = re.compile(r'\[snap:\d+\]: D (\d+) ([A-Za-z0-9+/=]+)$')
rx_end = re.compile(r'\[snap:\d+\]: END (\S+)$')
buf = b''; cur = None; end = time.time() + secs
log = open(os.path.join(out, 'log.txt'), 'w')
def finish(name, w, h, bpp, chunks, bad):
    data = b''.join(chunks)
    px = bytearray()
    rec = 2 + bpp
    for i in range(0, len(data) - rec + 1, rec):
        n = data[i] | data[i + 1] << 8
        if bpp == 2:
            v = data[i + 2] | data[i + 3] << 8
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            p = bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255))
        else:
            b_, g_, r_, a_ = data[i + 2:i + 6]
            p = bytes((r_, g_, b_, a_))
        px += p * n
    ok = len(px) == w * h * 4 and not bad
    print(name, w, h, 'OK' if ok else f'BAD px={len(px)//4}/{w*h} bad_lines={bad}', flush=True)
    if len(px) == w * h * 4:
        open(os.path.join(out, f'{name}_{w}x{h}.rgba'), 'wb').write(px)
while time.time() < end:
    buf += s.read(65536)
    while b'\n' in buf:
        line, buf = buf.split(b'\n', 1)
        t = ansi.sub('', line.decode(errors='replace')).strip()
        if m := rx_begin.search(t):
            cur = [m[1], int(m[2]), int(m[3]), int(m[4]), [], 0, 0]
        elif (m := rx_data.search(t)) and cur:
            if int(m[1]) != cur[6]:
                cur[5] += 1
            try:
                cur[4].append(base64.b64decode(m[2], validate=True))
            except Exception:
                cur[5] += 1
            cur[6] = int(m[1]) + 1
        elif (m := rx_end.search(t)) and cur:
            finish(*cur[:6]); cur = None
        elif '[snap' in t:
            cur and print('corrupt line in', cur[0], flush=True); cur and cur.__setitem__(5, cur[5] + 1)
        else:
            log.write(t + '\n')
            if 'SNAPS DONE' in t:
                end = 0
log.close()
