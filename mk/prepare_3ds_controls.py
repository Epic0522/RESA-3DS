"""PAL decoder: HID already applied LCS radial response; avoid double deadzone."""
from pathlib import Path
import re
def patch_pad(gen):
    found=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text();m=re.search(r'void fn_00247ad0[^\n]*\n\{',s)
        if not m:continue
        end=s.find('\nvoid ',m.end());body=s[m.start():end]
        pattern=r'(    r2 = \(uint64_t\)\(int64_t\)\(int16_t\)rmb_lh\(m_, \(uint32_t\)\(\(uint64_t\)\(int64_t\)r18\), ([0246])\);\n    r2 = SX32\(\(uint32_t\)r2 \+ \(uint32_t\)-128\);)'
        matches=list(re.finditer(pattern,body));assert len(matches)==8
        for hit in reversed(matches):
            offset=hit[2]
            tail=body[hit.end():]
            jump=re.search(r'rmb_sh\(m_, \(uint32_t\)\(\(uint64_t\)\(int64_t\)r18\), '+offset+r', 0ull\); goto (L_[0-9a-f]+);',tail)
            assert jump
            insertion=f'\n    /* 3DS radial response is already applied in HID. */\n    rmb_sh(m_, (uint32_t)((uint64_t)(int64_t)r18), {offset}, r2); goto {jump[1]};'
            body=body[:hit.end()]+insertion+body[hit.end():]
        s=s[:m.start()]+body+s[end:];p.write_text(s);found+=1
    assert found==1

    # LCS 3DS high-detail vehicle range = native * .60. PAL stores squared
    # distances. Preserve low-detail render/fade ranges and pedestrian ranges.
    count=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text();m=re.search(r'void fn_00291f20[^\n]*\n\{',s)
        if not m:continue
        end=s.find('\nvoid ',m.end());body=s[m.start():end]
        for offset,reg,scale in [(2568,'f0',.36),(2572,'f1',.36),(2580,'f1',.0576)]:
            # Large vehicles: SA 150m -> LCS 60m * .60 = 36m.
            old=f'rmb_sw(m_, (uint32_t)((uint64_t)(int64_t)r28), {offset}, {reg});'
            assert body.count(old)==1
            body=body.replace(old,old.replace(f', {reg});',f', f2u(u2f({reg}) * {scale}f));'))
        s=s[:m.start()]+body+s[end:];p.write_text(s);count+=1
    assert count==1


def patch_world_detail(gen):
    """Earlier authored building replacements; no small-object distance cut."""
    found=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text();m=re.search(r'void fn_002713b0[^\n]*\n\{',s)
        if not m:continue
        end=s.find('\nvoid ',m.end());body=s[m.start():end]
        anchor='    f3 = fpu_min(f2, f0);'
        assert body.count(anchor)==1
        body=body.replace(anchor,"    f2=f2u(sa_world_detail_range(u2f(f2),u2f(f0),rmb_lb(m_,(uint32_t)r17,54)&7u,(uint32_t)r18,rmb_lb(m_,(uint32_t)r28,3980)));\n"+anchor,1)
        s=s[:m.start()]+body+s[end:]
        s=s.replace('#include "main.h"','#include "main.h"\n#include "sa_world_detail.h"',1)
        p.write_text(s);found+=1
    assert found==1
