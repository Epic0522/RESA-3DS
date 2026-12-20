"""Read owner PAL ISO; stage native OPs in trilogy MVD format and loading map."""
from pathlib import Path
import argparse,hashlib,json,struct,subprocess,sys,tempfile
from collections import Counter
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT))
from ps2rc.convert.iso9660 import IsoImage
from ps2rc.movies import pss
from ps2rc.xmb.ps2tex import parse,decode
from PIL import Image

def packets(data):
    import re
    starts=list(re.finditer(b'\x00\x00(?:\x00)?\x01',data))
    for i,m in enumerate(starts):
        end=starts[i+1].start() if i+1<len(starts) else len(data)
        if end>m.end():yield b'\0\0\1'+data[m.end():end]
def run(args):subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-y',*map(str,args)],check=True)
def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('iso');ap.add_argument('out',type=Path);a=ap.parse_args();a.out.mkdir(parents=True,exist_ok=True)
    sources={}
    with IsoImage(a.iso) as iso, tempfile.TemporaryDirectory(prefix='sa-intro-') as tmp:
        tmp=Path(tmp)
        for name in ['VCPAL','OPEN1PAL']:
            data=iso.read('MOVIES/'+name+'.PSS');sources[name]=hashlib.sha256(data).hexdigest();src=tmp/(name+'.PSS');src.write_bytes(data)
            hdr,body,st=pss.sound(data);pcm,frames,dropped=pss.deinterleave_pcm16(hdr,body)
            shift=round(((st['first_audio_pts'] or 0)-(st['first_video_pts'] or 0))*hdr['rate']/90000);fb=hdr['channels']*2
            pcm=b'\0'*(shift*fb)+pcm if shift>0 else pcm[-shift*fb:]
            wav=tmp/(name+'.wav');pss.write_wav(str(wav),pcm,hdr['channels'],hdr['rate'])
            video=tmp/(name+'.h264')
            run(['-i',src,'-an','-vf','fps=24,scale=320:240:flags=lanczos,transpose=clock','-c:v','libx264','-profile:v','baseline','-level','3.0','-pix_fmt','yuv420p','-preset','slow','-b:v','600k','-maxrate','750k','-bufsize','1500k','-g','48','-bf','0','-threads','1','-f','h264',video])
            run(['-i',wav,'-ac','1','-ar','32000','-c:a','pcm_s16le','-f','s16le',a.out/(name+'.pcm')])
            with (a.out/(name+'.3mv')).open('wb') as f:
                f.write(struct.pack('<8sHHII',b'R3MVD01',240,320,24,1))
                for p in packets(video.read_bytes()):assert len(p)<=1024*1024;f.write(struct.pack('<I',len(p)));f.write(p)
                f.write(b'\0'*4)
            print(name,'source',len(data),'bytes; PCM',frames,'frames',hdr['rate'],'Hz; shift',shift,flush=True)
        data=iso.read('MODELS/FRONTEN2.TXD');sources['FRONTEN2.TXD']=hashlib.sha256(data).hexdigest()
        im=next(decode(t).convert('RGB') for t in parse(data) if t.name=='map')
        # Sample SA's own ocean, not the VC ocean constant.
        ocean=Counter(im.getdata()).most_common(1)[0][0]
        assert ocean[2]>ocean[1]>ocean[0]
        canvas=Image.new('RGBA',(320,240),(*ocean,255));canvas.paste(im.resize((240,240),Image.Resampling.BILINEAR),(40,0));canvas.save(a.out/'loading-map.png')
        (a.out/'loading-map.rgba').write_bytes(canvas.tobytes())
    files=[dict(path=p.name,bytes=p.stat().st_size,sha256=hashlib.sha256(p.read_bytes()).hexdigest()) for p in sorted(a.out.iterdir()) if p.suffix in ['.3mv','.pcm','.rgba']]
    (a.out/'manifest.json').write_text(json.dumps(dict(source_sha256=sources,ocean_rgb=ocean,files=files),indent=2)+'\n')
    from merge_3ds_intro import merge
    merge(a.out,a.out)
    for name in ('VCPAL.3mv','VCPAL.pcm','OPEN1PAL.3mv','OPEN1PAL.pcm'):
        (a.out/name).unlink()
    print('SA ocean:',ocean,'staged joined OP and map',flush=True)
if __name__=='__main__':main()
