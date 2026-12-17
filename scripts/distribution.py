"""Assemble one server ZIP, per-platform plug-ins and a shared source archive."""
from hashlib import sha256
from pathlib import Path
import os
import shutil
import stat
import struct
import subprocess
import tarfile
from zipfile import ZipFile, ZIP_DEFLATED

tag = os.environ['TAG']
licenses = Path('server-licenses')
licenses.mkdir()
shutil.copy('licenses/opus-COPYING.txt', licenses)


def verify_universal(path):
    with path.open('rb') as binary:
        magic, count = struct.unpack('>II', binary.read(8))
        if magic != 0xcafebabe or count != 2:
            raise ValueError(f'Expected Universal 2: {path}')
        slices = [struct.unpack('>IIIII', binary.read(20)) for _ in range(count)]
        if {s[0] for s in slices} != {0x01000007, 0x0100000c}:
            raise ValueError(f'Missing arm64 or x86_64: {path}')
        for cpu, _, offset, size, _ in slices:
            binary.seek(offset)
            if (offset + size > path.stat().st_size or
                    struct.unpack('<II', binary.read(8)) != (0xfeedfacf, cpu)):
                raise ValueError(f'Invalid Mach-O slice: {path}')


source = Path('source')
modules = source / 'server/node_modules'
for path in sorted((source / 'vendor').glob('*/*')):
    if path.name.upper().startswith(('LICENSE','COPYING','NOTICE')) and path.is_file():
        dest = licenses / 'Rust' / path.relative_to(source / 'vendor')
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(path, dest)
for path in modules.rglob('LICENSE'):
    dest = licenses / 'npm' / path.relative_to(modules)
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy(path, dest)
mit = (modules / 'simple-yenc/LICENSE').read_text().split('\n',1)[1]
(licenses / 'npm/wasm-audio-decoders.txt').write_text(
    'opus-decoder and @wasm-audio-decoders/common\nCopyright 2021-2026 Ethan Halsall\n'+mit)


def create_root(platform):
    root = Path(f'RAL-{tag}-{platform}')
    root.mkdir()
    for doc in ['LICENSE', 'NOTICE.md', 'docs/START-HERE.txt', 'docs/RAL-Guide.pdf']:
        shutil.copy(doc, root)
    return root


def bundle(platform, servers):
    root = create_root('Plugins-' + platform)
    target = root / "Plugins"
    target.mkdir()
    artifact, = Path('plugins').glob(f'RAL-*-{platform}.zip')
    subprocess.run(['unzip', '-q', str(artifact), '-d', 'unpacked'], check=True)
    package = Path('unpacked') / artifact.stem
    for fmt in ['RAL.clap', 'RAL.vst3']:
        shutil.move(package / fmt, target / fmt)
    shutil.copytree(package / 'licenses', root / 'Licenses')
    name = 'ral-server.exe' if platform == 'windows-x64' else 'ral-server'
    server_dir = servers / platform
    server_dir.mkdir()
    server = server_dir / name
    shutil.copy(Path('native', 'ral-server-' + platform, name), server)
    server.chmod(0o755)
    for example in ['ral.example.toml','ral.local.toml']:
        shutil.copy(Path('standalone', example), server_dir)
    if platform == 'windows-x64':
        (server_dir / 'Start-Local.cmd').write_bytes(Path('deploy/start-local.cmd').read_text().replace('\n','\r\n').encode())
    else:
        launcher = server_dir / ('Start-Local.command' if platform == 'macos-universal' else 'Start-Local.sh')
        shutil.copy('deploy/start-local.sh', launcher)
        launcher.chmod(0o755)
    if platform == 'macos-universal':
        verify_universal(server)
        for fmt in ['RAL.clap', 'RAL.vst3']:
            binary, = (target / fmt / 'Contents/MacOS').iterdir()
            verify_universal(binary)
            binary.chmod(0o755)
    else:
        suffix = 'so' if platform == 'linux-x64' else 'vst3'
        vst, = (target / 'RAL.vst3/Contents').glob(f'*/RAL.{suffix}')
        for binary in [server, vst, target / 'RAL.clap']:
            if binary.stat().st_size < 100000:
                raise ValueError(f'Unexpected file size: {binary}')

    return pack(root)


def pack(root):
    with (root / 'SHA256SUMS').open('w') as checks:
        for path in sorted(root.rglob('*')):
            if path.is_file() and path.name != 'SHA256SUMS':
                checks.write(f'{sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n')
    output = Path(str(root) + '.zip')
    with ZipFile(output, 'w', ZIP_DEFLATED, strict_timestamps=False) as package:
        for path in sorted(root.rglob('*')):
            if path.is_symlink():
                raise ValueError(f'Unexpected symbolic link: {path}')
            package.write(path, compress_type=0 if path.suffix=='.gz' else ZIP_DEFLATED)
    with ZipFile(output) as package:
        if package.testzip():
            raise ValueError('ZIP integrity check failed')
        for entry in package.infolist():
            if Path(entry.filename).name in ('ral-server', 'Start-Local.sh', 'Start-Local.command', 'RAL'):
                if not (entry.external_attr >> 16) & stat.S_IXUSR:
                    raise ValueError(f'Missing executable bit: {entry.filename}')
    return output


servers = create_root('Servers')
shutil.copytree(licenses, servers / 'Licenses')
files = [bundle(p, servers) for p in ('linux-x64', 'windows-x64', 'macos-universal')]
files.append(pack(servers))
cpp, = Path('plugins').glob('*Corresponding-Source.tar.gz')
openssl, = Path('plugins').glob('OpenSSL-*-Source.tar.gz')
sources = Path(f'RAL-{tag}-Sources.tar.gz')
with tarfile.open(sources, 'w:gz', compresslevel=2) as archive:
    archive.add(source, arcname='RAL')
    archive.add(cpp, arcname='Plugin-dependencies.tar.gz')
    archive.add(openssl, arcname=openssl.name)
with Path('SHA256SUMS').open('w') as checks:
    for asset in [*files, sources]:
        checks.write(f'{sha256(asset.read_bytes()).hexdigest()}  {asset.name}\n')
