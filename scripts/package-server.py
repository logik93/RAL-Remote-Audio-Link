"""Package the four binaries downloaded by server-release.yml."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import os

version = os.environ['TAG'].removeprefix('server-')
source = Path('source')
modules = source / 'server/node_modules'
for platform in ('linux-x64','windows-x64','macos-arm64','macos-x64'):
    name = 'ral-server.exe' if platform.startswith('windows') else 'ral-server'
    binary = Path('native', 'ral-server-' + platform, name)
    if binary.stat().st_size < 1_000_000:
        raise ValueError(f'Incomplete binary for {platform}')
    binary.chmod(0o755)
    with ZipFile(f'release/RAL-Server-{version}-{platform}.zip','w',ZIP_DEFLATED,strict_timestamps=False) as z:
        z.write(binary,name)
        for doc in ['LICENSE','docs/RAL-Server-PL.pdf','licenses/opus-COPYING.txt']:
            z.write(doc,Path(doc).name)
        for path in sorted((source/'vendor').glob('*/*')):
            if path.name.upper().startswith(('LICENSE','COPYING','NOTICE')) and path.is_file():
                z.write(path,'licenses/'+str(path.relative_to(source/'vendor')))
        for path in modules.rglob('LICENSE'):
            z.write(path,'licenses/npm/'+str(path.relative_to(modules)))
        mit = (modules/'simple-yenc/LICENSE').read_text().split('\n',1)[1]
        z.writestr('licenses/npm/wasm-audio-decoders.txt',
                   'opus-decoder and @wasm-audio-decoders/common\nCopyright 2021-2026 Ethan Halsall\n'+mit)
