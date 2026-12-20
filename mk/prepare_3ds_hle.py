"""Stage the translated code and the 3DS HLE sources for the ARM linker."""
import argparse
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--work', type=Path, default=ROOT / 'build/3ds-sa')
    args = ap.parse_args()
    work = args.work.resolve()
    os.environ['PS2RC_WORK'] = str(work)
    os.environ['PS2RC_DISC'] = str(work / 'disc')
    os.environ['PS2RC_ANALYSIS'] = str(work / 'analysis')
    from ps2rc import pack as packs
    from ps2rc.convert.build import Builder, BuildOptions
    from ps2rc.convert.steps import Progress
    pack = packs.load('SLES-52541_v2.01')
    build = work / 'arm-hle'
    hle = build / 'hle'
    hle.mkdir(parents=True, exist_ok=True)
    # Retire copied experimental standalone frontend; keep source history.
    for retired in ('sa_frontend.c','sa_frontend.h','sa_frontend_3ds.c','sa_texture_arena.c','sa_texture_arena.h'):
        (hle/retired).unlink(missing_ok=True)
    opts = BuildOptions(natives=False, layout=False, audio_model=True,
                        splash=False, profile=pack.get('profile.public'))
    builder = Builder(str(ROOT), pack, str(build), None, opts, Progress(),
                      dict(os.environ), str(build / 'prepare.log'))
    hooks, zones = builder.profile_hooks(), builder.profile_zones()
    combined_hooks = build / 'hooks-3ds.def'
    extra=(ROOT / 'hle/3ds/hooks_extra.def').read_text()
    replacements=set(re.findall(r'^HOOK\(([0-9a-f]+),',extra,re.M))
    public='\n'.join(line for line in Path(hooks).read_text().splitlines()
        if not ((m:=re.match(r'^TRACE\(([0-9a-f]+),',line)) and m.group(1) in replacements))
    combined_hooks.write_text(public + '\n' + extra)
    hooks = str(combined_hooks)
    zones_3ds=build / 'zones-3ds.def'
    zones_text=Path(zones).read_text()
    zones_text=re.sub(r'(ZONE\((?:002c3df0|00283900),\s*[^,]+,)\s*0\)',r'\1 PZF_GUEST)',zones_text)
    zones_text=re.sub(r'(ZONE\(00283900,\s*[^,]+,)\s*PZF_HW\)', r'\1 PZF_GUEST|PZF_HW)', zones_text)
    zones_3ds.write_text(zones_text)
    zones=str(zones_3ds)

    def run(script, *arguments):
        subprocess.run([sys.executable, str(ROOT / script), *map(str, arguments)],
                       cwd=ROOT, check=True)

    argv = [work / 'phase6psp/trans', hooks, build / 'gen',
            work / 'phase6psp/patch_v4', '--trapset', work / 'phase6psp/trapset.txt',
            '--textpatch', pack.path('build.textpatch'), '--fix-mfc0', '--zones', zones]
    for cf in pack.get('build.callflush', []):
        argv += ['--callflush', cf]
    if pack.get('build.sites'):
        argv += ['--sites', pack.path('build.sites')]
    run('ps2rc/pipeline/prepare_gen.py', *argv)
    from prepare_3ds_streaming import patch_stream_batch, patch_conversion_budget, patch_preload_radius
    patch_stream_batch(build / 'gen')
    patch_conversion_budget(build / 'gen')
    patch_preload_radius(build / 'gen')
    from prepare_3ds_fx import patch_fx
    patch_fx(build / 'gen')
    from prepare_3ds_menu import patch_menu
    patch_menu(build / 'gen')
    from prepare_3ds_controls import patch_pad
    patch_pad(build / 'gen')
    from prepare_3ds_controls import patch_world_detail
    patch_world_detail(build / 'gen')
    def copy_changed(source, target):
        source, target = Path(source), Path(target)
        if not target.exists() or source.read_bytes() != target.read_bytes():
            shutil.copyfile(source, target)
    for source in (ROOT / 'hle/core').iterdir():
        if source.suffix in ('.h', '.c'):
            copy_changed(source, hle / source.name)
    # Compile the host raster bridge alongside the PICA backend.
    for folder in [Path(pack.expand(p)) for p in pack.get('build.sources', [])] + [
            Path(pack.dir) / 'engine/render/host']:
        for source in folder.iterdir():
            if source.is_file() and source.suffix in ('.c', '.h'):
                copy_changed(source, hle / source.name)
    for source in (ROOT / 'hle/3ds').iterdir():
        if source.suffix not in ('.c', '.cpp', '.h') or source.name.startswith(('c3d_', 'platform_test', 'sa_frontend', 'sa_texture_arena')):
            continue
        copy_changed(source, hle / source.name)
    for name in ('sa_controls_art.h','sa_ceiling_smoke_art.h','sa_cash_art.h', 'sa_install_manifest.h', 'sa_music_config.h'):
        copy_changed(work / 'assets' / name, hle / name)
    for cheat_source in (build/'gen').glob('main_*.c'):
        text=cheat_source.read_text()
        anchor='void fn_0059d7e0(R5900Ctx *c)\n{'
        if anchor in text:
            text=text.replace('#include "main.h"','#include "main.h"\nextern void sa_cheats_tick(R5900Ctx*);',1)
            text=text.replace(anchor,anchor+'\n    sa_cheats_tick(c);',1)
            cheat_source.write_text(text)
    # Public IOP sound driver and portable SPU2 mixer; no PSP audio backend.
    (hle / 'rt').mkdir(exist_ok=True)
    for folder in (ROOT / 'audio', Path(pack.dir) / 'engine/sound',
                   Path(pack.dir) / 'engine/sound/host'):
        for source in folder.iterdir():
            if source.is_file() and source.suffix in ('.c', '.h'):
                copy_changed(source, hle / source.name)
    for source in (ROOT / 'ps2rc/iop/rt').iterdir():
        if source.is_file() and source.suffix in ('.c', '.h'):
            copy_changed(source, hle / 'rt' / source.name)
    copy_changed(Path(pack.dir) / 'iop/snd_glue.c', hle / 'rt/snd_glue.c')
    copy_changed(Path(pack.dir) / 'iop/snd_unit.c', hle / 'snd_unit.c')
    subprocess.run([sys.executable, '-m', 'ps2rc.iop', 'gen',
                    str(work / 'disc/SYSTEM/IOPAUDIO.IRX'), '--sym', 'sndd_irx',
                    '-o', str(hle / 'rt/snddrv_gen.c')], cwd=ROOT, check=True)
    from prepare_3ds_touch import cook
    cook(ROOT / 'gamefiles/bottom_touch.png', hle / 'sa_touch_art.h')
    copy_changed(ROOT / 'runtime/r5900_rt.c', hle / 'r5900_rt.c')
    copy_changed(ROOT / 'hle/host/hle_mcfs_host.c', hle / 'hle_mcfs_host.c')
    copy_changed(Path(pack.dir) / 'vu/vu0_gen_glue.c', hle / 'vu0_gen_glue.c')
    from ps2rc.vu.micro_gen import generate
    (hle / 'rt').mkdir(exist_ok=True)
    generate(str(work / 'disc/SLES_525.41'), str(hle / 'rt/vu0_prog0_gen.c'),
             chain=0x005A2A00, entries=[0x020, 0x068, 0x3A0], sym='vu0p',
             mode='memory', code_fnv64='56ED8DEBD7AFAE57')
    copy_changed(hooks, hle / 'hooks.def')
    run('ps2rc/bind.py', hooks, hle / 'hle_bind.h', hle,
        *[pack.expand(p) for p in pack.get('build.sources', [])])
    run('ps2rc/pack.py', 'cheader', pack.dir, hle / 'hle_pack.h')
    run('ps2rc/pipeline/patch_rt_header.py', ROOT / 'runtime/r5900_rt.h',
        hle / 'rt/r5900_rt.h', '--mode', 'psp', '--alias', 'call', '--maskbase', '--y', 'mb,be')
    print('Public-profile HLE prepared:', build)


if __name__ == '__main__':
    main()
