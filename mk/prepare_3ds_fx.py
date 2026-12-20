"""Gate only PAL native loop emission, after time wrap and before all primitives.
Never skip particle updates, rendering, script/native lifetime, or one-shot FX.
"""
from pathlib import Path
def patch_fx(gen):
 p=Path(gen)/'main_039.c';s=p.read_text()
 decl='extern int hle_3ds_fx_emit(R5900Ctx*,uint32_t);\nextern void hle_3ds_fx_created(uint32_t);\n'
 if decl not in s:s=s.replace('#include "main.h"','#include "main.h"\n'+decl,1)
 anchor='void fn_003d5e70(R5900Ctx *c)\n{'
 init='\n    hle_3ds_fx_created(c->r[4].w[0]);'
 if anchor+init not in s:
  assert s.count(anchor)==1;s=s.replace(anchor,anchor+init,1)
 anchor='L_003d6730:;'
 gate='\n    if(!hle_3ds_fx_emit(c,(uint32_t)r18))goto L_003d68c8;'
 if anchor+gate not in s:
  assert s.count(anchor)==1;s=s.replace(anchor,anchor+gate,1)
 p.write_text(s)
if __name__=='__main__':
 import sys;patch_fx(sys.argv[1])
