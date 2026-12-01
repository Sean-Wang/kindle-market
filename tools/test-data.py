#!/usr/bin/env python3
from pathlib import Path
import json,subprocess,shlex
ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'build/native';tool=json.loads((OUT/'toolchain.json').read_text())
frameworks=[]
libs=shlex.split(subprocess.run(['sh',str(OUT/'curl/curl-config'),'--static-libs'],capture_output=True,text=True,check=True).stdout)
for i,flag in enumerate(libs):
 if flag=='-framework' and i+1<len(libs):frameworks+=['-framework',libs[i+1]]
for source,name in [('core_test.c','core-test'),('market_test.c','market-test'),('network_gate_test.c','network-gate-test')]:
 args=tool['cc']+['-std=c11','-D_DEFAULT_SOURCE','-g','-fsanitize=address,undefined','-I'+str(ROOT/'src'),'-I'+str(ROOT/'vendor'),'-I'+str(Path(tool['prefix'])/'include'),str(ROOT/'src/core.c'),str(ROOT/'src/market.c'),str(ROOT/'vendor/cJSON.c'),str(ROOT/'test'/source)]
 if source=='network_gate_test.c':args+=tool['libraries']+frameworks
 args+=['-pthread','-lm','-o',str(OUT/name)]
 compiled=subprocess.run(args,capture_output=True,text=True);log=OUT/(name+'-验证日志.txt');log.write_text(compiled.stdout+compiled.stderr)
 if compiled.returncode:print('数据验证程序未完成编译，诊断已保存。');raise SystemExit(1)
 result=subprocess.run([str(OUT/name),str(ROOT/'market-calendar.json'),str(ROOT/'test/market_cases.json')],capture_output=True,text=True)
 log.write_text(log.read_text()+result.stdout+result.stderr)
 if result.returncode:print('数据验证发现问题，诊断已保存。');raise SystemExit(1)
 print(result.stdout.strip())
