"""Reject test builds and developer-only files before packaging or signing."""
from pathlib import Path, PurePosixPath
import argparse
import re
import xml.etree.ElementTree as ET

# Inspect both narrow literals and Qt's UTF-16 strings. The separate QRC
# inventory check below also catches compressed QML that a byte scan misses.
QA_MARKERS = (
    '--exam-check', '--exam-images', '--learn-check', '--learn-images',
    'InteractionExams.inc', 'InteractionLabs.inc', 'ExamSetup.inc', 'ExamBranch.inc', 'ExamPress.inc', 'ExamLibrary.inc',
    'NR_NETLAB_PROBE_V1', 'NR_NETLAB_GUEST_V1',
    '--provider-check', '--lease-check', '--lease-images', '--native6-check', '--native6-images', '--gre-check', '--gre-images', '--station-check', '--station-images', '--screen-check', '--screen-images', '--dns-check', '--dns-images', '--air-images',
    '--cable-check', '--cable-images', '--speed-check', '--speed-images', '--tree-check', '--tree-images', '--ospf-check', '--ospf-images', '--bgp-check', '--bgp-images', '--ipv6-check', '--ipv6-images',
    '--room-check', 'roomDemoDark', 'roomFlat', 'InteractionRoom.inc',
    'bgpClassicDark', 'ospf6StubDark',
    'NetRunner-Updater-QA', 'NetRunner-Windows-QA', 'InteractionWaveClass.inc',
    '--arrival-check', '--palette-hover-check', '--canvas-check', '--canvas-images', '--choices-check', '--choices-images', '--pet-check', '--pet-images', '--draft-check',
    '--capture', '--test-ui', '--pan-test', '--dev-ui', '--ui-percent', '--qml-startup',
    '--samsung', '--virtual-display', '--screens', '--air-check',
    'NETTRACER_XVFB', 'S24E391', 'SAM0C12', 'Review.qml.inc', 'qa_scenes',
    'benchmarkNetwork', 'waveCornerDark', 'function review(', 'feedbackStats',
    'MZ-test-only', 'runInteractions', 'UpdateHarness', 'ReportHarness',
    '--report-check', '--report-images', '--report-server-check', '--report-fixtures', 'ReportResponse',
    'Проверка доставки из урока ARP', 'Проверка доставки из урока DNS', '--update-report-check', '--update-delivery-check', '--update-isolation-check', '--windows-live',
    '--update-current-check', '--liveupdate-check', 'Verified catalog', 'Check evidence',
    'synthetic-private-host', 'Проверка отчёта о сбое обновления',
)
PRIVATE = {'.pcap', '.pcapng', '.cpio', '.initrd', '.deb', '.qcow2', '.sh',
           '.py', '.pyc', '.ps1', '.inc', '.pdb', '.cpp', '.rs', '.dpapi',
           '.pfx', '.ppk', '.key', '.pem', '.log', '.sqlite', '.sqlite3', '.db', '.ndjson', '.ntbak', '.wsgi', '.draft'}


def check_executable(data):
    if not data.startswith(b'MZ'):
        raise ValueError('Windows application expected')
    found = [s for s in QA_MARKERS if any(s.encode(enc) in data for enc in
                                          ('utf-8', 'utf-16le', 'utf-16be'))]
    if found:
        raise ValueError('Test code in application: ' + ', '.join(found))


def check_names(names, product='NetRunner'):
    if product not in {'NetTracer', 'NetRunner'}:
        raise ValueError('Unknown product')
    app = product.casefold() + '.exe'
    seen = set()
    for raw in names:
        path = PurePosixPath(raw.replace('\\', '/').casefold())
        if path in seen or '..' in path.parts or path.is_absolute():
            raise ValueError(f'Unexpected package path: {raw}')
        seen.add(path)
        if ('tests' in path.parts or 'qttest' in path.parts or 'report-fixtures' in path.parts
                or 'netlab' in path.parts or path.name in {'packages.lock', 'vmlinuz'}
                or path.name.endswith(('.cpio.gz', '.cpio.xz', '.cpio.zst'))
                or path.name in {'report-fixture.json', 'reportharness.h', 'reports.sqlite3-journal'}
                or path.suffix in PRIVATE
                or path.name.startswith(('test_', 'review.qml.', 'interactionair.', 'interactionarrival.', 'interactionhover.', 'interactionroom.', 'parallel_ui.'))
                or (path.suffix == '.exe' and str(path) != app)):
            raise ValueError(f'Developer file in application: {raw}')
    if PurePosixPath(app) not in seen:
        raise ValueError('Application executable missing')


def check_build(exe):
    base = exe.parent
    cache = (base / 'CMakeCache.txt').read_text(encoding='utf-8')
    if not re.search(r'^BUILD_TESTING:BOOL=(?:OFF|FALSE|NO|0)$', cache, re.M | re.I):
        raise ValueError('Build with -NoTests before packaging')
    if re.search(r'^NETRUNNER_DEVELOPER_LAB:\w+=(?!OFF$|FALSE$|NO$|0$)', cache, re.M | re.I):
        raise ValueError('Developer network lab is not permitted in production')
    if 'CMAKE_BUILD_TYPE:STRING=Release' not in cache.splitlines():
        raise ValueError('Release configuration required')
    qrc = base / '.qt' / 'rcc'
    files = ET.parse(qrc / 'nettracer_raw_qml_0.qrc').iterfind('.//file')
    resources = [Path(f.text) for f in files]
    if not any(path.name == 'Main.qml' for path in resources):
        raise ValueError('No application QML found')
    for path in resources:
        text = path.read_text(encoding='utf-8')
        if 'tests' in path.parts or any(marker in text for marker in QA_MARKERS):
            raise ValueError(f'Test resource in application: {path.name}')
    check_executable(exe.read_bytes())


def check_guides(folder):
    """Catch missing offline manuals and illustrations before creating the ZIP."""
    folder = folder.resolve()
    for doc in (folder / 'README.md', folder / 'CHANGELOG.md', *(folder / 'docs').glob('*.md')):
        if not doc.is_file():
            raise ValueError(f'Missing guide: {doc.name}')
        for link in re.findall(r'\]\(([^)]+)\)', doc.read_text(encoding='utf-8')):
            if link.startswith(('https://', 'http://', '#')):
                continue
            target = (doc.parent / link.split('#', 1)[0]).resolve()
            if folder not in target.parents or not target.exists():
                raise ValueError(f'Broken local link in {doc.name}: {link}')


def check_app(folder):
    check_names(p.relative_to(folder).as_posix() for p in folder.rglob('*') if p.is_file())
    check_executable((folder / 'NetRunner.exe').read_bytes())
    check_guides(folder)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--build', type=Path)
    mode.add_argument('--app', type=Path)
    args = parser.parse_args()
    if args.build:
        check_build(args.build)
    else:
        check_app(args.app)
    print('Release guard OK')
