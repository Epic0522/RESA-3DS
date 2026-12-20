"""Identify a supported disc and generate game C without a PSP toolchain.

Game-derived outputs stay under the ignored build directory. This prepares
translation inputs only; it neither stages a playable game nor builds a ROM.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from ps2rc.convert.disc import open_disc, iso_meta
from ps2rc.convert.identify import identify
from ps2rc.convert.recipe import Recipe


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('iso', type=Path)
    ap.add_argument('--work', type=Path, default=ROOT / 'build/3ds-sa')
    ap.add_argument('--jobs', type=int, default=2)
    args = ap.parse_args()
    source = args.iso.resolve()
    work = args.work.resolve()
    before = source.stat()
    disc = open_disc(str(source))
    identity = identify(disc, str(ROOT))
    pack = identity.pack
    if not pack or pack.name != 'SLES-52541_v2.01' or identity.to_dict().get('elf_sha256') != '67458503d86d3000546cbccc5a7b2746b4c5172e7c787c24d74424ea01a8a85c':
        raise SystemExit('Expected SLES-52541 PAL v2.01')
    recipe = Recipe(pack)
    print(json.dumps(identity.to_dict(), indent=2), flush=True)
    dirs = {k: work / v for k, v in [('disc', 'disc'), ('analysis', 'analysis'),
                                     ('translation', 'phase6psp/trans')]}
    for p in (*dirs.values(), work / 'logs'):
        p.mkdir(parents=True, exist_ok=True)
    records = {}
    names = ['SYSTEM.CNF', identity.boot, 'SYSTEM/IOPAUDIO.IRX'] + pack.get('overlays.files', [])
    for name in names:
        entry = disc.find(name)
        if entry is None:
            raise RuntimeError('Missing disc file: ' + name)
        target = dirs['disc'] / name
        target.parent.mkdir(exist_ok=True,parents=True)
        disc.copy_to(entry, str(target))
        digest = hashlib.sha256(target.read_bytes()).hexdigest()
        if digest != hashlib.sha256(disc.read(entry)).hexdigest():
            raise RuntimeError('Extraction verification failed: ' + name)
        records[name] = {'size': target.stat().st_size, 'sha256': digest}
    (work / 'discmap.txt').write_text(disc.discmap_text(), encoding='ascii')
    (work / 'iso_meta.bin').write_bytes(iso_meta(disc, 'synthetic'))
    for rel in recipe.get('convert.analysis_files', []):
        target = dirs['analysis'] / Path(rel).name
        shutil.copyfile(Path(pack.dir) / rel, target)
    receipt = dict(identity=identity.to_dict(), extracted=records,
                   source_size=before.st_size, source_mtime_ns=before.st_mtime_ns)
    (work / 'input-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')
    ctx = dict(repo=str(ROOT), work=str(work), **{k: str(v) for k, v in dirs.items()})
    env = dict(os.environ, PS2RC_WORK=str(work), PS2RC_DISC=str(dirs['disc']),
               PS2RC_ANALYSIS=str(dirs['analysis']), PS2RC_TRANSLATE_JOBS=str(max(1, args.jobs)))
    steps = [('analysis', c) for c in recipe.get('convert.analysis', [])]
    steps += [('translate', recipe.get('convert.translate'))]
    steps += [('extras', c) for c in recipe.get('convert.extras', [])]
    for i, (label, command) in enumerate(steps):
        cmd = [sys.executable] + [recipe.expand(arg, ctx) for arg in command]
        log = work / 'logs' / f'{i:02d}-{label}.log'
        print(f'{label}: {cmd} -> {log}', flush=True)
        with log.open('w') as stream:
            subprocess.run(cmd, cwd=ROOT, env=env, stdout=stream,
                           stderr=subprocess.STDOUT, check=True)
    after = source.stat()
    if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
        raise RuntimeError('Source image changed during preparation')
    print(f'Translation prepared at {dirs["translation"]}', flush=True)


if __name__ == '__main__':
    main()
