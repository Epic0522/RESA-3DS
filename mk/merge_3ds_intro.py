"""Join the two verified SA OPs into one H264 sequence with a seekable chapter.

Inputs are the owner's previously cooked R3MVD01 movies. Decode/re-encode once
so both chapters share one encoder/SPS and MVD lifetime. No game data backup.
"""
from pathlib import Path
import argparse, hashlib, json, struct, subprocess, tempfile
import re

def packets(data):
    starts=list(re.finditer(b'\x00\x00(?:\x00)?\x01',data))
    for i,m in enumerate(starts):
        end=starts[i+1].start() if i+1<len(starts) else len(data)
        if end>m.end(): yield b'\0\0\1'+data[m.end():end]

def run(args):
    subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-y',*map(str,args)],check=True)


HEADER = struct.Struct('<8sHHIIIIII')

def unpack(path):
    data = path.read_bytes()
    assert struct.unpack_from('<8sHHII', data) == (b'R3MVD01\0', 240, 320, 24, 1)
    raw = bytearray(); offset = 20; frames = 0
    while True:
        size = struct.unpack_from('<I', data, offset)[0]; offset += 4
        if not size: break
        assert 0 < size <= 1024*1024 and offset+size <= len(data)
        nal = data[offset:offset+size]; offset += size
        assert nal[:3] == b'\0\0\1'
        raw += nal; frames += (nal[3]&31) in (1,5)
    assert offset == len(data) and frames
    return raw, frames

def merge(movies,stage):
    from types import SimpleNamespace
    a=SimpleNamespace(movies=Path(movies),stage=Path(stage))
    a.stage.mkdir(parents=True,exist_ok=True)
    manifest=json.loads((a.stage/'manifest.json').read_text())
    old={e['path']:e for e in manifest['files']}
    inputs={}
    for name in ('VCPAL','OPEN1PAL'):
        for ext in ('.3mv','.pcm'):
            p=a.movies/(name+ext); e=old[p.name]
            assert p.stat().st_size==e['bytes'] and hashlib.sha256(p.read_bytes()).hexdigest()==e['sha256']
            inputs[p.name]=e['sha256']
    with tempfile.TemporaryDirectory(prefix='sa-joined-op-') as td:
        td=Path(td); counts=[]
        for name in ('VCPAL','OPEN1PAL'):
            raw,count=unpack(a.movies/(name+'.3mv')); counts.append(count)
            (td/(name+'.h264')).write_bytes(raw)
        boundary,total=counts[0],sum(counts)
        video=td/'joined.h264'
        # Both inputs were encoded at 24 fps by stage_3ds_intro.py. On
        # FFmpeg 6.1.1, overriding their timestamps can duplicate the first frame.
        run(['-i',td/'VCPAL.h264','-i',td/'OPEN1PAL.h264',
             '-filter_complex','[0:v]setpts=PTS-STARTPTS[a];[1:v]setpts=PTS-STARTPTS[b];[a][b]concat=n=2:v=1:a=0[v]',
             '-map','[v]','-an','-r','24','-c:v','libx264','-profile:v','baseline','-level','3.0',
             '-pix_fmt','yuv420p','-preset','slow','-b:v','600k','-maxrate','750k','-bufsize','1500k',
             '-g','48','-bf','0','-threads','1','-x264-params','aud=1:repeat-headers=1:scenecut=0',
             '-force_key_frames',f'expr:eq(n,{boundary})','-f','h264',video])
        out=a.stage/'STARTUP.3mv'
        frame=0; seek=0; next_frame=HEADER.size
        with out.open('wb') as f:
            f.write(b'\0'*HEADER.size)
            for nal in packets(video.read_bytes()):
                assert len(nal)<=1024*1024
                if nal[3]&31 in (1,5):
                    if frame==boundary:
                        assert nal[3]&31==5
                        seek=next_frame
                    frame+=1
                f.write(struct.pack('<I',len(nal))); f.write(nal)
                if nal[3]&31 in (1,5): next_frame=f.tell()
            assert frame==total and seek
            f.write(b'\0'*4); f.seek(0)
            f.write(HEADER.pack(b'R3MVD02',240,320,24,1,total,boundary,seek,boundary*32000//24))
        pcm=bytearray()
        # Align chapter boundary and final audio to exact video sample times.
        for name,end in zip(('VCPAL','OPEN1PAL'),(boundary*32000//24,total*32000//24)):
            target=end*2-len(pcm); data=(a.movies/(name+'.pcm')).read_bytes()
            pcm += data[:target]; pcm += b'\0'*max(0,target-len(data))
        (a.stage/'STARTUP.pcm').write_bytes(pcm)
    retained=[e for e in manifest['files'] if e['path']=='loading-map.rgba']
    for name in ('STARTUP.3mv','STARTUP.pcm'):
        p=a.stage/name; retained.append(dict(path=name,bytes=p.stat().st_size,sha256=hashlib.sha256(p.read_bytes()).hexdigest()))
    manifest.update(files=retained,joined_from_sha256=inputs,
        startup=dict(format='R3MVD02',fps=24,frames=total,chapter_frame=boundary,chapter_offset=seek,chapter_sample=boundary*32000//24))
    (a.stage/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print(json.dumps(manifest['startup'],indent=2))
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('movies',type=Path);ap.add_argument('stage',type=Path)
    a=ap.parse_args();merge(a.movies,a.stage)
if __name__=='__main__':main()
