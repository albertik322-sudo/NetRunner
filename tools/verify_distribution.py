"""Read the Windows archives without installing. Requires binary-refinery."""
from pathlib import Path
from zipfile import ZipFile
from hashlib import sha256
import re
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
        names = [name for name in archive.namelist() if not name.endswith('/')]
        assert all(name.startswith('NetRunner/') for name in names)
        assert len({name.casefold() for name in names}) == len(names), 'Duplicate portable path'
        zipped = {name.removeprefix('NetRunner/'):digest(archive.read(name)) for name in names}
    assert zipped == entries, 'The portable archive differs from the app tree'
    setup = InnoArchive(bytearray((folder / f'NetRunner-{version}-Setup-x64.exe').read_bytes()))
    # Claim the complete solid stream before decoding the first file.
    unpackers = [(f, setup.extractor(f)) for f in setup.files]
    # Inno can use a single data location for multiple destinations. Its
    # last destination is the legacy shortcut alias. Verify the complete
    # installation table so the unconditional NetRunner entry is required.
    contents = [digest(setup.check_file(f, extract())) for f, extract in unpackers]
    installed = {}
    locations = set()
    for entry in setup.setup_info.Files:
        if entry.Type.name == 'UninstExe':
            continue
        assert entry.Type.name == 'UserFile' and not entry.external and not entry.Source
        path = entry.Destination.replace('\\', '/')
        assert path.startswith('{app}/'), 'Unexpected installer target'
        path = path.removeprefix('{app}/')
        assert path not in installed and 0 <= entry.Location < len(contents)
        assert entry.Condition.Check == ('HasLegacyExe' if path == 'NetTracer.exe' else ''), path
        installed[path] = contents[entry.Location]
        locations.add(entry.Location)
    assert locations == set(range(len(contents))), 'Unreferenced installer content'
    assert installed.pop('NetTracer.exe') == entries['NetRunner.exe'], 'Unexpected legacy executable'
    assert installed == entries, 'The installer differs from the app tree'
    print(f'{len(entries)} files match the app tree in both the installer and portable archive.')

def project_version(root):
    cmake = (root / 'CMakeLists.txt').read_text(encoding='utf-8')
    match = re.search(r'(?im)^\s*project\(\s*nettracer\s+VERSION\s+(\d+\.\d+\.\d+)\b', cmake)
    if not match:
        raise ValueError('Cannot identify the version in CMakeLists.txt')
    return match.group(1)


if __name__ == '__main__':
    root = Path(__file__).resolve().parents[1]
    check(root / 'dist', sys.argv[1] if len(sys.argv) > 1 else project_version(root))
