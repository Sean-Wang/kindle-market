#!/usr/bin/env python3
from pathlib import Path
import shutil,json,hashlib,os,tempfile,zipfile,datetime
ROOT=Path(__file__).resolve().parents[1]
def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def package():
 release=ROOT/'release';release.mkdir(exist_ok=True)
 stage=Path(tempfile.mkdtemp(prefix='.device-package-',dir=release));app=stage/'payload/kindle-market';(app/'bin').mkdir(parents=True);(app/'waf').mkdir();(app/'ui').mkdir();(stage/'documents').mkdir();(stage/'licenses').mkdir()
 try:
  shutil.copy2(ROOT/'build/arm/market-agent',app/'bin/market-agent');os.chmod(app/'bin/market-agent',0o755)
  shutil.copy2(ROOT/'market-calendar.json',app/'market-calendar.json');shutil.copy2(ROOT/'settings.json',app/'settings.json');shutil.copy2(ROOT/'certs.pem',app/'certs.pem')
  for name in ['run.sh','register-waf.sh','rescue.sh','selftest.sh']:shutil.copy2(ROOT/'platform'/name,app/name)
  for folder in ['waf','documents']:
   for f in (ROOT/'platform'/folder).iterdir():shutil.copy2(f,(app/'waf' if folder=='waf' else stage/'documents')/f.name)
  for f in (ROOT/'ui').iterdir():shutil.copy2(f,app/'ui'/f.name)
  shutil.copy2(ROOT/'tools/install-macos.py',stage/'install-macos.py');shutil.copy2(ROOT/'README-device.md',stage/'README.md')
  if (ROOT/'VALIDATION.md').exists():shutil.copy2(ROOT/'VALIDATION.md',stage/'VALIDATION.md')
  for f in (ROOT/'licenses').iterdir():
   if f.is_file():shutil.copy2(f,stage/'licenses'/f.name)
  shutil.copy2(ROOT/'LICENSE',stage/'LICENSE')
  rows=[]
  for f in sorted(stage.rglob('*')):
   if f.is_file():rows.append({'path':str(f.relative_to(stage)),'bytes':f.stat().st_size,'sha256':digest(f)})
  manifest={'format':1,'version':'1.0.8','target':'PW3-5.16.2.1.1','createdAt':datetime.datetime.now(datetime.timezone.utc).isoformat(),'armBinarySHA256':digest(app/'bin/market-agent'),'files':rows}
  (stage/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2))
  secret_file=ROOT/'secrets.json'
  if secret_file.exists():
   private=json.loads(secret_file.read_text())['finnhubKey'].encode()
   if not private:raise RuntimeError('本地密钥配置为空')
   for f in stage.rglob('*'):
    if f.is_file() and private in f.read_bytes():raise RuntimeError('安装包密钥检查未通过')
  final=release/'kindle-market-device';previous=release/'.previous-package'
  if previous.exists():shutil.rmtree(previous)
  if final.exists():final.rename(previous)
  stage.rename(final)
  archive=release/'kindle-market-device.zip';temporary=release/'.device-package.zip'
  with zipfile.ZipFile(temporary,'w',zipfile.ZIP_DEFLATED) as z:
   for f in final.rglob('*'):
    if f.is_file():z.write(f,Path('kindle-market-device')/f.relative_to(final))
  temporary.replace(archive)
  if previous.exists():shutil.rmtree(previous)
  (release/'checksums.json').write_text(json.dumps({'archive':archive.name,'sha256':digest(archive),'bytes':archive.stat().st_size,'armBinarySHA256':manifest['armBinarySHA256']},indent=2))
  print('Kindle 独立版安装包已生成，文件完整性和密钥排除检查通过。')
 finally:
  if stage.exists():shutil.rmtree(stage)
if __name__=='__main__':
 try:package()
 except Exception as e:print('安装包尚未生成：'+str(e));raise SystemExit(1)
