"""PAL-only ordinary-stream batch bound; retain native capacity and cleanup."""
from pathlib import Path
import re

def patch_stream_batch(gen):
    matches=[]
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text()
        m=re.search(r'void fn_002c3680[^\n]*\n\{',s)
        if not m:continue
        end=s.find('\nvoid ',m.start()+1)
        if end<0:end=len(s)
        body=s[m.start():end]
        old='r2 = ((int64_t)((uint64_t)(int64_t)r18) < (int64_t)16);'
        assert body.count(old)==2, 'PAL request/cleanup loop shape changed'
        # Bound only the accumulation loop. The second loop must clear ALL
        # unused entries to -1; shrinking its capacity would replay stale ids.
        body=body.replace(old,'r2 = ((int64_t)((uint64_t)(int64_t)r18) < (int64_t)hle_3ds_stream_batch_limit(c));',1)
        assert body.count(old)==1 and 'goto L_002c3da0;' in body
        s=s[:m.start()]+body+s[end:]
        s=s.replace('#include "main.h"','#include "main.h"\nextern unsigned hle_3ds_stream_batch_limit(R5900Ctx *);',1)
        p.write_text(s);matches.append(p)
    assert len(matches)==1, 'PAL request function missing/duplicated'


def patch_conversion_budget(gen):
    found=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text();m=re.search(r'void fn_002c2cd0[^\n]*\n\{',s)
        if not m:continue
        end=s.find('\nvoid ',m.end());body=s[m.start():end]
        anchor='L_002c2f48:;\n    r20 = (int32_t)(SX32((uint32_t)((uint64_t)(int64_t)r20) + (uint32_t)1));'
        assert body.count(anchor)==1 and 'L_002c30f0:;' in body
        body=body.replace(anchor,anchor+"\n    if(hle_3ds_stream_defer(c,(uint32_t)r30,(uint32_t)rmb_lw(m_,(uint32_t)r29,160),(unsigned)r20,(int32_t)r18)){r2=0;goto L_002c30f0;}")
        before='L_002c2dc8:;'
        assert body.count(before)==1
        body=body.replace(before,before+"\n    if(hle_3ds_stream_defer(c,(uint32_t)r30,(uint32_t)rmb_lw(m_,(uint32_t)r29,160),(unsigned)r20,-1)){r2=0;goto L_002c30f0;}")
        s=s[:m.start()]+body+s[end:]
        s=s.replace('#include "main.h"','#include "main.h"\nextern int hle_3ds_stream_defer(R5900Ctx*,uint32_t,uint32_t,unsigned,int32_t);',1)
        p.write_text(s);found+=1
    assert found==1


def patch_preload_radius(gen):
    """PAL AddModelsToRequestList: shrink only optional surrounding preloads."""
    found=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text();m=re.search(r'void fn_002c05d0[^\n]*\n\{',s)
        if not m:continue
        end=s.find('\nvoid ',m.end());body=s[m.start():end]
        assert body.count('0x42a00000u')==1 and body.count('0x42200000u')==1
        body=body.replace('    const R5900Mem m_', '    int sa_radius_reduced=0;\n    const R5900Mem m_',1)
        anchor='L_002c0638:;'
        assert body.count(anchor)==1
        body=body.replace(anchor,anchor+'''
    { float native_radius=u2f(f20);
      float radius=hle_3ds_stream_radius(c,native_radius,(uint32_t)r16);
      sa_radius_reduced=radius<native_radius; f20=f2u(radius); }
''')
        inner='r3 = (int32_t)(SX32((uint32_t)((uint64_t)(int64_t)r18) + (uint32_t)-1));'
        assert body.count(inner)==1
        # At48m, int(radius/50)-1 becomes-1; squaring it would expand the
        # unconditional inner sector ring. Keep only the centre sector.
        body=body.replace(inner,inner+'\n    if(sa_radius_reduced && r3<0)r3=0;')
        s=s[:m.start()]+body+s[end:]
        s=s.replace('#include "main.h"','#include "main.h"\nextern float hle_3ds_stream_radius(R5900Ctx*,float,uint32_t);',1)
        p.write_text(s);found+=1
    assert found==1
