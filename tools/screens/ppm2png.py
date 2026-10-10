import sys, zlib, struct
def conv(src, dst, scale=2):
    b=open(src,"rb").read()
    parts=b.split(b"\n",3); w,h=map(int,parts[1].split()); data=parts[3]
    W,H=w//scale,h//scale
    raw=bytearray()
    for y in range(0,H):
        raw.append(0); row=data[(y*scale)*w*3:(y*scale)*w*3+w*3]
        raw+=b"".join(row[x*scale*3:x*scale*3+3] for x in range(W))
    def chunk(t,d): return struct.pack(">I",len(d))+t+d+struct.pack(">I",zlib.crc32(t+d)&0xffffffff)
    open(dst,"wb").write(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",W,H,8,2,0,0,0))+chunk(b"IDAT",zlib.compress(bytes(raw),6))+chunk(b"IEND",b""))
for a in sys.argv[1:]:
    conv(a, a[:-4]+".png")
