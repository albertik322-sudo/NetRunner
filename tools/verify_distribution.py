"""Read the Windows archives without installing. Requires binary-refinery."""
from pathlib import Path
from zipfile import ZipFile
from hashlib import sha256
import sys
from refinery.lib.inno.archive import InnoArchive
from updates.release_guard import check_app

def check(folder, version):
    root = folder / 'NetRunner'
    check_app(root)
    def digest(data):
        return sha256(data).digest()
    entries = {p.relative_to(root).as_posix():digest(p.read_bytes()) for p in root.rglob('*') if p.is_file()}
    assert 'NetRunner.exe' in entries and 'platforms/qwindows.dll' in entries
    with ZipFile(folder / f'NetRunner-{version}-Portable-x64.zip') as archive:
        zipped = {name.removeprefix('NetRunner/'):digest(archive.read(name)) for name in archive.namelist() if not name.endswith('/')}
    assert zipped == entries, 'The portable archive differs from the app tree'
    setup = InnoArchive(bytearray((folder / f'NetRunner-{version}-Setup-x64.exe').read_bytes()))
    # Claim the complete solid stream before decoding the first file.
    unpackers = [(f, setup.extractor(f)) for f in setup.files]
    installed = {f.path.removeprefix('data/{app}/'):digest(setup.check_file(f, extract())) for f, extract in unpackers}
    # Inno may deduplicate the conditional copy used for old shortcuts.
    if 'NetTracer.exe' in installed:
        assert installed.pop('NetTracer.exe') == entries['NetRunner.exe'], 'Unexpected legacy executable'
    assert installed == entries, 'The installer differs from the app tree'
    print(f'{len(entries)} files match the app tree in both the installer and portable archive.')

if __name__ == '__main__':
    check(Path(__file__).resolve().parents[1] / 'dist',sys.argv[1] if len(sys.argv)>1 else '1.4.0')
