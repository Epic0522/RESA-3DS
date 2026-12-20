"""PAL menu resource cache: retain native art/layout, avoid PS2 world eviction."""
from pathlib import Path
import re

def patch_menu(gen):
    found=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text();m=re.search(r'void fn_002337e0[^\n]*\n\{',s)
        if not m:continue
        end=s.find('\nvoid ',m.end());body=s[m.start():end]
        # Stock PS2 makes room twice for 0x21000/0x4c000 menu dictionaries,
        # runs full world tidy, and drains streaming. 3DS uses separate host
        # texture allocations; these calls discard useful world resources.
        for target,count in [('002c5890',2),('002c7630',2),('002c7640',2),('00244590',1)]:
            call='fn_'+target+'(c);';assert body.count(call)==count,(target,body.count(call))
            body=body.replace(call,'/* 3DS menu: retain world streaming resources */')
        assert 'fn_003011b0(c)' in body and '368' in body
        s=s[:m.start()]+body+s[end:];p.write_text(s);found+=1
    assert found==1
    # Category confirmation alone services the complete sound engine here,
    # in addition to the regular frontend service. With independently clocked
    # SPU2 this can submit a newly keyed sound and immediately poll/retire it
    # again before the producer has consumed it. Leave event 1 queued for the
    # regular frontend service; retain every other event and service site.
    confirmation=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text()
        for line in s.splitlines():
            if '0x0023f014ull' not in line:continue
            assert line.count('fn_00580f70(c);')==1
            s=s.replace(line,line.replace('fn_00580f70(c);',
                '/* 3DS: submit category confirmation with regular frontend audio */'),1)
            p.write_text(s);confirmation+=1
    assert confirmation==1,confirmation
    # Category strip (game/brief/map/stats, controller/audio/gallery/display),
    # Leave page headings and all other native text alone. Set style BEFORE
    # its width measurements so native centring uses the new text metrics.
    category=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text()
        marker='r31 = (int32_t)(0x002421c8ull);  c->r[4].w[0] = (uint32_t)r4;'
        if marker in s:
            s=s.replace(marker, 'r4 = 1; '+marker, 1)
            p.write_text(s);category+=1
    assert category==1,category

    # PAL categories are 1..8; Controller is 5. Skip it in every direction,
    # before the original page-selection switch consumes the new category.
    changes={"0023f154":(5,8), "0023f27c":(5,6), "0023f38c":(5,6)}
    for label,(old,new) in changes.items():
        needle=f"L_{label}:;\n    r2 = SX32((uint32_t)0ull + (uint32_t){old});"
        hits=0
        for p in Path(gen).glob('main_*.c'):
            s=p.read_text()
            if needle in s:
                s=s.replace(needle,needle.replace(f"{old});",f"{new});"),1);p.write_text(s);hits+=1
        assert hits==1,(label,hits)
    # Three second-row items need two gaps rather than three. Controller's
    # width and draw become empty through the shared font-entry conversion.
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text();m=re.search(r'void fn_00242150[^\n]*\n\{',s)
        if not m:continue
        end=s.find('\nvoid ',m.end());body=s[m.start():end]
        needle='r6 = (int32_t)(SX32(0x42700000u));'
        assert body.count(needle)==1
        body=body.replace(needle,'r6 = (int32_t)(SX32(0x42200000u));')
        a=body.index('0x0024242cull');b=body.index('0x0024244cull')
        part=body[a:b];assert part.count('0x41a00000u')==1
        body=body[:a]+part.replace('0x41a00000u','0x00000000u')+body[b:]
        s=s[:m.start()]+body+s[end:];p.write_text(s)

    for p in Path(gen).glob('main_*.c'):
        s=p.read_text();needle="void fn_0023eda0(R5900Ctx *c)\n{"
        if needle in s:
            s=s.replace(needle,needle+"\n    if(rmb_lb((R5900Mem){c->ram,c->ram_mask},c->r[4].w[0],376)==5){\n        rmb_sb((R5900Mem){c->ram,c->ram_mask},c->r[4].w[0],376,6);\n        rmb_sb((R5900Mem){c->ram,c->ram_mask},c->r[4].w[0],369,3);\n    }",1)
            p.write_text(s)

    # Adjust the result slot at 0x7c3520. The bottom-right mission title
    # uses the next slot, handled by hle_controls_text_3ds.c.
    mission_title=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text()
        for line in s.splitlines():
            if '0x002af304ull' not in line:continue
            assert line.count('fn_002a8a00(c);')==1
            changed=line.replace('c->fpr[12].u = f12;', 'c->fpr[12].u = f2u(u2f(f12)*1.25f);').replace('c->fpr[13].u = f13;', 'c->fpr[13].u = f2u(u2f(f13)*1.25f);')
            assert changed!=line;s=s.replace(line,changed,1);mission_title+=1
        p.write_text(s)
    assert mission_title==1,mission_title

    # Only the paused-map zone label: fn_00238900 obtains the name through
    # fn_00294b60 at 00239238, keeps it in r19, and prints it at 002395dc.
    # Native FONT_MENU2 is the same wide UI face used by LOAD GAME; font1
    # is body/subtitle text. Do not intercept the global FontStyle setter.
    place_names=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text()
        for line in s.splitlines():
            if '0x00239530ull' not in line:continue
            assert 'fn_002a8bf0(c);' in line
            changed=line.replace('c->r[4].w[0] = (uint32_t)r4;',
                'r4 = 2; c->r[4].w[0] = (uint32_t)r4;',1)
            assert changed != line
            s=s.replace(line,changed,1);place_names+=1
        p.write_text(s)
    assert place_names==1,place_names

    # Restore native cutscene startup scheduling. Extra immediate sound-service
    # updates regressed full cutscene audio on hardware (Nov1 feedback).
    # The ordinary per-frame manager remains the sole owner of state advance.

    # Append the optional finale score row to the original Audio page. Use the
    # native toggle renderer, substituting its value only for our new row6.
    bgm=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text()
        needle='L_00235074:;\n    r2 = (uint64_t)rmb_lb(m_, (uint32_t)((uint64_t)(int64_t)r17), 90);'
        if needle in s:
            s=s.replace(needle,needle+'\n    if(rmb_lb(m_,(uint32_t)r17,369)==3 && r19==108)r2=sa_bgm_enabled();',1)
            s=s.replace('#include "main.h"','#include "main.h"\nextern int sa_bgm_enabled(void);\nextern void sa_bgm_menu_init(void);',1)
            for fn in ('002344c0','0023eda0'):
                needle='void fn_'+fn+'(R5900Ctx *c)\n{'
                assert needle in s
                s=s.replace(needle,needle+'\n    sa_bgm_menu_init();',1)
            p.write_text(s);bgm+=1
    assert bgm==1,bgm

    patch_bgm_radio(gen)
    patch_cutscene_gate(gen)

def patch_bgm_radio(gen):
    # Only the radio's four volume writes may mute/capture music. The guest
    # callee does not consume RA; the translator therefore need not spill RA
    # to c->r[31]. Never infer the caller by inspecting a stale context register.
    radio_writes=0
    for p in Path(gen).glob('main_*.c'):
        s=p.read_text()
        for line in s.splitlines():
            if not any('0x'+pc+'ull' in line for pc in ('00566d94','00566db0','00566dcc','00566de8')):continue
            assert line.count('fn_00558ab0(c);')==1
            s=s.replace(line,line.replace('fn_00558ab0(c);','sa_bgm_radio_channel(c);'),1)
            radio_writes+=1
        if 'sa_bgm_radio_channel(c);' in s:
            s=s.replace('#include "main.h"','#include "main.h"\nextern void sa_bgm_radio_channel(R5900Ctx*);',1)
            p.write_text(s)
    assert radio_writes==4,radio_writes

def patch_cutscene_gate(gen):
    starts=clocks=gains=packets=ends=0
    for p in Path(gen).glob('*.c'):
        s=p.read_text();original=s
        for line in s.splitlines():
            if '0x008907f0ull' in line and 'fn_005819e0(c);' in line:
                s=s.replace(line,line.replace('fn_005819e0(c);','if(sa_cutscene_start_wait(c)){rmb_sw(m_,(uint32_t)r28,6856,4);goto L_00890b20;} fn_005819e0(c);'),1);starts+=1
            if '0x0055a198ull' in line and 'fn_005819f0(c);' in line:
                s=s.replace(line,line.replace('fn_005819f0(c);','if(!sa_cutscene_zero_end_wait())fn_005819f0(c);'),1);ends+=1
            if '0x0055a150ull' in line and 'fn_0055a490(c);' in line:
                s=s.replace(line,line.replace('fn_0055a490(c);','fn_0055a490(c); sa_cutscene_gain_staged(c);'),1);gains+=1
        for line in s.splitlines():
            if '0x0055a08cull' in line and 'fn_0055a390(c);' in line:
                s=s.replace(line,line.replace('fn_0055a390(c);','sa_cutscene_keyon(c);'),1)
                s=s.replace('#include "main.h"','#include "main.h"\nextern void sa_cutscene_keyon(R5900Ctx*);',1)
        needle='L_008907f0:;\n'
        if needle in s:
            s=s.replace(needle,needle+'    if(sa_cutscene_clock_wait(c))goto L_00890b20;\n',1);clocks+=1
        needle='void fn_00557de0(R5900Ctx *c)\n{'
        if needle in s:
            a=s.index(needle);b=s.index('\nvoid ',a+len(needle));part=s[a:b]
            needle='rmb_sb(m_, (uint32_t)((uint64_t)(int64_t)r16), 98, 0ull);'
            assert part.count(needle)==1
            part=part.replace(needle,needle+'\n    sa_cutscene_packet_sent();',1)
            s=s[:a]+part+s[b:];packets+=1
        if s!=original:
            first=s.index('\n',s.index('#include '))
            decl='\nextern int sa_cutscene_start_wait(R5900Ctx*),sa_cutscene_clock_wait(R5900Ctx*),sa_cutscene_zero_end_wait(void);\nextern void sa_cutscene_gain_staged(R5900Ctx*),sa_cutscene_packet_sent(void);'
            s=s[:first]+decl+s[first:];p.write_text(s)
    assert (starts,clocks,gains,packets,ends)==(1,1,1,1,1),(starts,clocks,gains,packets,ends)
