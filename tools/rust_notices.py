"""Collect notices for all resolved Rust crates and the Rust standard library.
Run after cargo build --locked. No network access is required.
"""
import hashlib
import json
import subprocess
from pathlib import Path
import shutil

root = Path(__file__).resolve().parents[1]
rust = root / 'src/wireguard'
licenses = root / 'LICENSES'
library = licenses/'Rust'
library.mkdir(exist_ok=True)
sysroot = Path(subprocess.check_output(['rustc','--print','sysroot'],text=True).strip())
docs = sysroot / 'share/doc/rust'
shutil.copyfile(docs/'COPYRIGHT-library.html', library/'COPYRIGHT-library.html')
shutil.copytree(docs/'licenses', library/'licenses', dirs_exist_ok=True)
data = json.loads(subprocess.check_output(['cargo','metadata','--locked','--format-version','1','--offline','--filter-platform','x86_64-pc-windows-msvc'],cwd=rust))
included = []
for package in data['packages']:
    if not package['source']:
        continue
    name = package['name']
    version = package['version']
    folder = Path(package['manifest_path']).parent
    files = sorted(f for f in folder.iterdir() if f.name.lower().startswith(('license','notice','copyright','copying')) and f.is_file())
    if name.startswith('jflib-'):
        # Ship the original crate source, including the MPL-2.0 public
        # suffix data and the accompanying license from jflib-netpkt.
        extras = folder / 'licenses'
        if extras.is_dir():
            files.extend(sorted(f for f in extras.rglob('*') if f.is_file() and 'license' in f.name.lower()))
        cache = folder.parents[2] / 'cache' / folder.parent.name
        source = cache / f'{name}-{version}.crate'
        archive = library / 'sources'
        archive.mkdir(exist_ok=True)
        assert source.is_file(), f'Missing archive for {name}'
        import tomllib
        lock = tomllib.loads((rust/'Cargo.lock').read_text(encoding="utf-8"))
        checksum = next(p['checksum'] for p in lock['package'] if p['name']==name and p['version']==version)
        assert hashlib.sha256(source.read_bytes()).hexdigest()==checksum
        shutil.copyfile(source,archive/source.name)
    if name == 'boringtun':
        vcs = json.loads((folder/'.cargo_vcs_info.json').read_text())
        assert vcs['git']['sha1'] == '051c9d47dc9c5cb36e461b7d36dcd673820dc98b'
        files.append(licenses/'BoringTun-BSD-3-Clause.txt')
    assert files, f"Missing license for {name}"
    sections = [f'{name} {version}  ({package["license"]})',f'https://crates.io/crates/{name}/{version}']
    for f in files:
        sections.extend(['',f.name,'',f.read_text(encoding='utf-8').strip()])
    included.append('\n'.join(sections))
(library/'CRATES.txt').write_text(('\n\n'+'='*72+'\n\n').join(included)+'\n',encoding='utf-8')
print(f'{len(included)} crate notices collected')
