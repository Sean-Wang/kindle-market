#!/usr/bin/env python3
from pathlib import Path
import subprocess,json,sys,shlex
ROOT=Path(__file__).resolve().parents[1]
formatter=ROOT/'tools/python/clang_format/data/bin/clang-format'
if formatter.exists():subprocess.run([str(formatter),'-i',*[str(p) for p in (ROOT/'src').glob('*.c')],*[str(p) for p in (ROOT/'src').glob('*.h')]],check=True)
for target in sys.argv[1:] or ['arm','native']:
 out=ROOT/'build'/target; tool=json.loads((out/'toolchain.json').read_text());prefix=Path(tool['prefix'])
 args=tool['cc']+['-std=c11','-D_DEFAULT_SOURCE','-O2','-Wall','-Wextra','-Werror','-DCJSON_NESTING_LIMIT=64','-I'+str(ROOT/'vendor'),'-I'+str(prefix/'include'),'-I'+str(ROOT/'src'),str(ROOT/'src/core.c'),str(ROOT/'src/market.c'),str(ROOT/'src/agent.c'),str(ROOT/'vendor/cJSON.c')]+tool['libraries']+['-pthread','-lm']
 if target=='arm':args+=['-static','-Wl,--gc-sections','-s']
 else:
  libs=subprocess.run(['sh',str(out/'curl/curl-config'),'--static-libs'],capture_output=True,text=True,check=True).stdout
  extra=shlex.split(libs)
  for i,flag in enumerate(extra):
   if flag=='-framework' and i+1<len(extra):args+=['-framework',extra[i+1]]
 args+=['-o',str(out/'market-agent')]
 r=subprocess.run(args,capture_output=True,text=True)
 (out/'应用构建日志.txt').write_text(r.stdout+r.stderr)
 if r.returncode:print(('设备' if target=='arm' else '本机')+'应用编译未完成，请查看构建日志。');raise SystemExit(r.returncode)
 print(('设备' if target=='arm' else '本机')+'行情程序编译完成。')
