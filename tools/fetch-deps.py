#!/usr/bin/env python3
"""下载并核验固定版本的官方构建依赖，不读取行情密钥。"""
import hashlib
import json
from pathlib import Path
import subprocess
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
TARGETS = {
    'zig.tar.xz': ('tools', 'zig-aarch64-macos-0.15.2'),
    'mbedtls.tar.bz2': ('vendor', 'mbedtls-3.6.8'),
    'curl-8.23.0.tar.xz': ('vendor', 'curl-8.23.0'),
}


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def main():
    entries = {row['name']: row for row in json.loads((ROOT / 'dependency-receipt.json').read_text())}
    for name, (parent, folder) in TARGETS.items():
        entry = entries[name]
        archive = ROOT / 'tools' / name
        if not archive.exists() or digest(archive) != entry['sha256']:
            temporary = archive.with_name(archive.name + '.download')
            try:
                print('正在下载构建依赖：' + folder, flush=True)
                with urllib.request.urlopen(entry['url'], timeout=120) as response, temporary.open('wb') as output:
                    while True:
                        chunk = response.read(1024 * 1024)
                        if not chunk:
                            break
                        output.write(chunk)
                if digest(temporary) != entry['sha256']:
                    raise ValueError('下载文件校验未通过：' + folder)
                temporary.replace(archive)
            finally:
                temporary.unlink(missing_ok=True)
        target = ROOT / parent / folder
        if not target.exists():
            result = subprocess.run(['tar', '-xf', str(archive), '-C', str(ROOT / parent)], capture_output=True)
            if result.returncode or not target.is_dir():
                raise ValueError('依赖解压未完成：' + folder)
        print('依赖校验及目录准备完成：' + folder, flush=True)


if __name__ == '__main__':
    try:
        main()
    except Exception as error:
        (ROOT / 'tools/依赖准备诊断.log').write_text(str(error))
        print('依赖准备未完成，诊断已保存在本机。')
        raise SystemExit(1)
