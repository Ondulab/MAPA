"""Génère des WAV de test pour test_wav.c (stdlib uniquement)."""
import struct, sys, os

def write(path, ch, rate, bits, fmt, frames, extensible=False, extra_chunk=False):
    ba = ch * bits // 8
    data = bytearray()
    for i in range(frames):
        vals = [0.5, -0.25][:ch] if i == 0 else [0.1] * ch
        for v in vals:
            if fmt == 3:
                data += struct.pack('<f', v)
            elif bits == 16:
                data += struct.pack('<h', int(v * 32768))
            elif bits == 24:
                data += struct.pack('<i', int(v * 8388608))[:3]
            else:
                data += struct.pack('<i', int(v * 2147483648 if v < 1 else 2147483647))
    if extensible:
        guid_tail = b'\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71'
        fmt_chunk = struct.pack('<HHIIHHHHIH', 0xFFFE, ch, rate, rate * ba, ba, bits, 22, bits, 3, fmt) + guid_tail
    else:
        fmt_chunk = struct.pack('<HHIIHH', fmt, ch, rate, rate * ba, ba, bits)
    body = b'WAVE' + b'fmt ' + struct.pack('<I', len(fmt_chunk)) + fmt_chunk
    if extra_chunk:
        lst = b'INFOISFT\x05\x00\x00\x00mapa\x00\x00'
        body += b'LIST' + struct.pack('<I', len(lst)) + lst
    body += b'data' + struct.pack('<I', len(data)) + bytes(data)
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', len(body)) + body)

d = sys.argv[1]
os.makedirs(d, exist_ok=True)
write(f'{d}/m16_48k.wav', 1, 48000, 16, 1, 4800)
write(f'{d}/s24_44k.wav', 2, 44100, 24, 1, 4410)
write(f'{d}/sf32_48k_ext_list.wav', 2, 48000, 32, 3, 480, extensible=True, extra_chunk=True)
write(f'{d}/s32_48k.wav', 2, 48000, 32, 1, 100)
open(f'{d}/not_a_wav.txt', 'w').write('hello world, not a wav')
