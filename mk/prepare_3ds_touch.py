"""Cook existing RGBA8 control art into C arrays; preserve the source PNG."""
from pathlib import Path
import struct
import zlib

def cook(source, output):
    data=Path(source).read_bytes()
    assert data[:8]==b'\x89PNG\r\n\x1a\n'
    offset=8; packed=bytearray(); width=height=0
    while offset<len(data):
        size=struct.unpack_from('>I',data,offset)[0]
        tag=data[offset+4:offset+8]; chunk=data[offset+8:offset+8+size]
        crc=struct.unpack_from('>I',data,offset+8+size)[0]
        assert zlib.crc32(tag+chunk)&0xffffffff==crc
        if tag==b'IHDR':
            width,height,depth,color,comp,filt,interlace=struct.unpack('>IIBBBBB',chunk)
            assert (width,height,depth,color,comp,filt,interlace)==(320,240,8,6,0,0,0)
        elif tag==b'IDAT': packed.extend(chunk)
        offset+=size+12
    raw=zlib.decompress(packed); stride=width*4
    assert len(raw)==height*(stride+1)
    pixels=bytearray(width*height*4)
    for y in range(height):
        mode=raw[y*(stride+1)]; assert mode<=4
        for x in range(stride):
            a=pixels[y*stride+x-4] if x>=4 else 0
            b=pixels[(y-1)*stride+x] if y else 0
            c=pixels[(y-1)*stride+x-4] if y and x>=4 else 0
            p=a+b-c; pa,pb,pc=abs(p-a),abs(p-b),abs(p-c)
            predictor=(0,a,b,(a+b)//2,a if pa<=pb and pa<=pc else b if pb<=pc else c)[mode]
            pixels[y*stride+x]=(raw[y*(stride+1)+1+x]+predictor)&255
    parts=((23,26,125,79),(173,26,125,79),(28,120,256,102),(284,120,8,102))
    text=['/* Generated from the unchanged shared GTA control PNG. */']
    for i,(x,y,w,h) in enumerate(parts):
        rgba=b''.join(pixels[(row*width+x)*4:(row*width+x+w)*4] for row in range(y,y+h))
        text.append(f'static const unsigned char sa_touch_part_{i}[] = {{'+','.join(map(str,rgba))+'};')
    text.append('static const struct {int x,y,w,h; const unsigned char *rgba;} sa_touch_parts[] = {')
    text.extend(f'{{{x},{y},{w},{h},sa_touch_part_{i}}},' for i,(x,y,w,h) in enumerate(parts))
    text.append('};\n')
    target=Path(output); cooked='\n'.join(text)
    if not target.exists() or target.read_text()!=cooked: target.write_text(cooked)
