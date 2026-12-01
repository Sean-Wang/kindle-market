#!/usr/bin/env python3
"""仅复制本应用到已经识别且完成越狱的 Kindle；不格式化、不修改书籍。"""
from pathlib import Path
import argparse,hashlib,json,os,plistlib,re,shutil,subprocess,sys,tempfile
class ChineseParser(argparse.ArgumentParser):
 def error(self,message):self.exit(2,'参数无效，请使用帮助查看中文说明。\n')
def checksum(path):
 h=hashlib.sha256()
 with path.open('rb') as stream:
  for block in iter(lambda:stream.read(1024*1024),b''):h.update(block)
 return h.hexdigest()
def verify_package(package):
 manifest=json.loads((package/'manifest.json').read_text())
 if manifest.get('format')!=1 or manifest.get('target')!='PW3-5.16.2.1.1':raise ValueError('安装包格式或目标设备不正确。')
 for item in manifest['files']:
  relative=Path(item['path'])
  if relative.is_absolute() or '..' in relative.parts:raise ValueError('安装包路径无效。')
  f=package/relative
  if f.is_symlink() or not f.is_file() or f.stat().st_size!=item['bytes'] or checksum(f)!=item['sha256']:raise ValueError('安装包文件缺失或完整性校验失败。')
 return manifest
def inspect_mount(mount):
 mount=mount.resolve()
 if mount.parent!=Path('/Volumes') or not mount.is_dir():raise ValueError('请先连接能传文件的数据线，等待出现 Kindle 磁盘。')
 r=subprocess.run(['/usr/sbin/diskutil','info','-plist',str(mount)],capture_output=True)
 if r.returncode:raise ValueError('无法核对 Kindle 磁盘信息。')
 info=plistlib.loads(r.stdout)
 if str(info.get('VolumeName','')).casefold()!='kindle' or info.get('Internal',False):raise ValueError('目标不是已确认的 Kindle 外置卷，未复制任何文件。')
 fs=str(info.get('FilesystemType','')).lower()+' '+str(info.get('FilesystemName','')).lower()
 if 'msdos' not in fs and 'fat' not in fs:raise ValueError('目标文件系统与本设备不符，已停止。')
 if not (mount/'documents').is_dir() or not (mount/'system').is_dir():raise ValueError('目标缺少 Kindle 目录特征，已停止。')
 return mount
def read_key(path):
 values=[]
 for line in path.read_text().splitlines():
  if line.strip().startswith('FINNHUB_API_KEY='):values.append(line.strip().split('=',1)[1].strip().strip('"').strip("'"))
 if len(values)!=1 or not re.fullmatch(r'[A-Za-z0-9_-]{16,159}',values[0]):raise ValueError('密钥文件中须有一条有效的 FINNHUB_API_KEY 配置。')
 return values[0]
def copy_application(package,mount,key):
 source=package/'payload/kindle-market';dest=mount/'extensions/kindle-market';docs=mount/'documents'
 if dest.exists():raise ValueError('目标已有本应用目录，已保留原文件。请先备份并核对后再安装。')
 entries=list((package/'documents').iterdir())
 if any((docs/f.name).exists() for f in entries):raise ValueError('书库里有同名启动文件，未覆盖。请先核对现有文件。')
 needed=sum(f.stat().st_size for f in package.rglob('*') if f.is_file())*2+10*1024*1024
 if shutil.disk_usage(mount).free<needed:raise ValueError('Kindle 可用空间不足，尚未复制。')
 dest.parent.mkdir(exist_ok=True);stage=Path(tempfile.mkdtemp(prefix='.kindle-market-stage-',dir=dest.parent));written=[];committed=False
 try:
  for f in source.rglob('*'):
   target=stage/f.relative_to(source)
   if f.is_dir():target.mkdir(parents=True,exist_ok=True)
   else:
    target.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(f,target)
    if checksum(target)!=checksum(f):raise ValueError('复制后校验失败，已停止安装。')
  secret=stage/'secrets.json'
  with os.fdopen(os.open(secret,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600),'w') as stream:
   json.dump({'finnhubKey':key},stream);stream.flush();os.fsync(stream.fileno())
  stage.rename(dest);committed=True
  for f in entries:
   target=docs/f.name
   with os.fdopen(os.open(target,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o644),'wb') as stream:
    written.append(target);stream.write(f.read_bytes());stream.flush();os.fsync(stream.fileno())
  os.sync() if hasattr(os,'sync') else None
 except Exception:
  for target in written:
   try:target.unlink()
   except OSError:pass
  try:shutil.rmtree(dest if committed else stage)
  except OSError:pass
  raise
 return dest
def main():
 parser=ChineseParser(description='向第七代 Paperwhite 复制自选行情安装包。',add_help=False,usage='安装工具 [--mount 挂载位置] [--install --key-file 密钥文件]')
 parser._optionals.title='选项';parser.add_argument('-h','--help',action='help',help='显示此帮助')
 parser.add_argument('--mount',default='/Volumes/Kindle',help='Kindle 挂载位置，默认 /Volumes/Kindle')
 parser.add_argument('--install',action='store_true',help='核对并复制本应用；不带此项时只检查连接')
 parser.add_argument('--key-file',type=Path,help='含 FINNHUB_API_KEY 的本地配置文件；不会输出密钥')
 args=parser.parse_args();package=Path(__file__).resolve().parent
 try:
  verify_package(package);mount=inspect_mount(Path(args.mount));print('Kindle 磁盘和安装包完整性检查通过。')
  if not args.install:print('本次仅检查连接，尚未复制。');return 0
  if not (mount/'documents/JAILBROKEN.txt').is_file():raise ValueError('尚未发现本次越狱完成标记，请先完成 WinterBreak2 越狱。')
  if not args.key_file:raise ValueError('请使用 --key-file 指定已有的密钥配置文件。')
  copy_application(package,mount,read_key(args.key_file));print('应用与启动入口已复制，密钥已在设备单独配置。');print('请安全推出 Kindle，先点击“行情自检”，再点击“自选行情”。');return 0
 except Exception as error:
  print('尚未完成安装：'+(str(error) if isinstance(error,ValueError) else '文件读写或设备连接出现问题，请保留当前文件并重新检查。'));return 1
if __name__=='__main__':raise SystemExit(main())
