#!/usr/bin/env python3
from pathlib import Path
import os,shutil,subprocess,json,sys,shlex
ROOT=Path(__file__).resolve().parents[1]
ZIG=next((ROOT/'tools').glob('zig-aarch64-macos-*/zig'))
TLS=next((ROOT/'vendor').glob('mbedtls-3.6.*'))
CURL=next((ROOT/'vendor').glob('curl-8.*'))
JOBS='4'
def run(args,cwd,env,log):
 result=subprocess.run([str(x) for x in args],cwd=cwd,env=env,stdout=log,stderr=subprocess.STDOUT)
 if result.returncode:raise RuntimeError('编译步骤失败，请查看本地构建日志。')
def build(target):
 out=ROOT/'build'/target;out.mkdir(parents=True,exist_ok=True)
 prefix=out/'prefix';prefix.mkdir(exist_ok=True)
 cc=[str(ZIG),'cc','-target','arm-linux-musleabi','-mcpu=cortex_a9'] if target=='arm' else ['clang']
 ar=[str(ZIG),'ar'] if target=='arm' else ['ar']
 ranlib=[str(ZIG),'ranlib'] if target=='arm' else ['ranlib']
 common=['-O2','-fPIC','-ffunction-sections','-fdata-sections','-I'+str(ROOT/'src')]
 env=os.environ.copy();env.update({'CC':shlex.join(cc),'AR':shlex.join(ar),'RANLIB':shlex.join(ranlib),'CFLAGS':shlex.join(common),'LDFLAGS':'-pthread','PKG_CONFIG':'/usr/bin/false'})
 with (out/'构建日志.txt').open('w') as log:
  tls=out/'tls'
  if not tls.exists():shutil.copytree(TLS,tls)
  print(('设备' if target=='arm' else '本机')+'安全连接组件正在编译。',flush=True)
  config=tls/'include/mbedtls/mbedtls_config.h'
  original=config.read_text()
  if 'KINDLE_MARKET_ENTROPY' not in original:
   config.write_text(original+'\n/* KINDLE_MARKET_ENTROPY */\n#define MBEDTLS_NO_PLATFORM_ENTROPY\n#define MBEDTLS_ENTROPY_HARDWARE_ALT\n#define MBEDTLS_THREADING_C\n#define MBEDTLS_THREADING_PTHREAD\n')
  if (tls/'library/libmbedcrypto.a').exists(): (tls/'library/libmbedcrypto.a').unlink()
  run(['make','-j'+JOBS,'lib','CC='+env['CC'],'AR='+env['AR'],'CFLAGS='+env['CFLAGS']],tls,env,log)
  run(cc+common+['-I'+str(tls/'include'),'-c',str(ROOT/'src/entropy.c'),'-o',str(out/'km_entropy.o')],ROOT,env,log)
  run(ar+['rcs',str(tls/'library/libmbedcrypto.a'),str(out/'km_entropy.o')],ROOT,env,log)
  (prefix/'lib').mkdir(exist_ok=True);(prefix/'include').mkdir(exist_ok=True)
  for name in ['libmbedtls.a','libmbedx509.a','libmbedcrypto.a']:shutil.copy2(tls/'library'/name,prefix/'lib'/name)
  for name in ['mbedtls','psa']:
   dest=prefix/'include'/name
   if dest.exists():shutil.rmtree(dest)
   shutil.copytree(tls/'include'/name,dest)
  curl=out/'curl';curl.mkdir(exist_ok=True)
  args=[str(CURL/'configure'),'--prefix='+str(prefix),'--disable-shared','--enable-static','--enable-websockets','--with-mbedtls='+str(prefix),'--disable-proxy','--disable-manual','--disable-docs','--disable-ldap','--disable-ldaps','--disable-ftp','--disable-file','--disable-tftp','--disable-dict','--disable-telnet','--disable-pop3','--disable-imap','--disable-smtp','--disable-rtsp','--disable-gopher','--disable-mqtt','--without-zlib','--without-brotli','--without-zstd','--without-libpsl','--without-libidn2','--without-nghttp2','--without-nghttp3','--without-ngtcp2','--without-libssh','--without-libssh2','--without-gssapi','--without-ca-bundle','--without-ca-path','--enable-threaded-resolver']
  if target=='arm':args.append('--host=arm-linux-musleabi')
  env['CPPFLAGS']=shlex.join(['-I'+str(prefix/'include'),'-I'+str(ROOT/'src')])
  env['LIBS']='-pthread -lm'
  print(('设备' if target=='arm' else '本机')+'行情网络组件正在配置。',flush=True)
  run(args,curl,env,log)
  run(['make','-j'+JOBS,'-C','lib'],curl,env,log)
  shutil.copy2(curl/'lib/.libs/libcurl.a',prefix/'lib/libcurl.a')
  if (prefix/'include/curl').exists():shutil.rmtree(prefix/'include/curl')
  shutil.copytree(CURL/'include/curl',prefix/'include/curl')
  (out/'toolchain.json').write_text(json.dumps({'cc':cc,'common':common,'prefix':str(prefix),'libraries':[str(prefix/'lib'/name) for name in ['libcurl.a','libmbedtls.a','libmbedx509.a','libmbedcrypto.a']]},indent=2))
 print(('设备' if target=='arm' else '本机')+'依赖编译完成。',flush=True)
try:
 for target in sys.argv[1:] or ['arm','native']:build(target)
except Exception as error:
 print('构建未完成：'+str(error),flush=True);raise SystemExit(1)
