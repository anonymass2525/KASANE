"""Lossless editor readback and PCM made from actual plug-in output."""
from array import array
from pathlib import Path
import math
import struct
import sys
import wave
import zlib

def png_chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

def editor(data, out):
    w, h = 960, 548
    if len(data) != 4*w*h:
        raise ValueError("invalid DIB")
    rgb = bytearray(3*w*h)
    for i in range(3):
        rgb[i::3] = data[2-i::4]
    rows = b"".join(b"\0" + rgb[i:i+w*3] for i in range(0,len(rgb),w*3))
    out.write_bytes(b"\x89PNG\r\n\x1a\n" +
                    png_chunk(b"IHDR",struct.pack(">IIBBBBB",w,h,8,2,0,0,0)) +
                    png_chunk(b"IDAT",zlib.compress(rows,9)) + png_chunk(b"IEND",b""))

def audio(data, out):
    values = array("f", data)
    if sys.byteorder != "little" or len(values) != 2*48000*15 or not all(abs(x)<1 for x in values):
        raise ValueError("unexpected song data")
    pcm = array("h", (round(x*32767) for x in values))
    with wave.open(str(out),"wb") as f:
        f.setparams((2,2,48000,0,"NONE","not compressed"))
        f.writeframes(pcm.tobytes())
    print(f"Windows render peak {20*math.log10(max(map(abs,values))):.2f} dBFS")

def vlq(n):
    value=bytes([n & 127])
    while n>127:
        n >>= 7
        value=bytes([128|(n & 127)])+value
    return value

def song_midi(examples):
    def read(name):
        for line in (examples/name).read_text(encoding="ascii").splitlines():
            yield map(int,line.split())
    events=[(s,bytes([0x90 if v else 0x80,k,v])) for s,k,v in read("Revoice-notes.txt")]
    events.extend((s,bytes([0xb0,1,v])) for s,id,v in read("Revoice-controls.txt") if id==141)
    # 30,000 ticks/beat at 96 bpm is exactly one tick per 48 kHz sample.
    track=b"\x00\xff\x51\x03"+(625000).to_bytes(3,"big")+b"\0\xff\x58\x04\x04\x02\x18\x08"
    t=0
    for at,event in sorted(events):
        track+=vlq(at-t)+event
        t=at
    track+=vlq(720000-t)+b"\xff\x2f\x00"
    (examples/"Revoice-96bpm.mid").write_bytes(
        b"MThd"+struct.pack(">IHHH",6,0,1,30000)+b"MTrk"+struct.pack(">I",len(track))+track)

def generate(build, deliver, version):
    editor((build/"editor.bgra").read_bytes(),deliver/"KASANE-Editor.png")
    audio((build/"Revoice.f32").read_bytes(),deliver/f"KASANE-v{version}-Revoice.wav")
    song_midi(deliver/"examples")
