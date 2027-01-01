"""Package only the tested plugin, its settings and distribution notices."""

import os
import subprocess
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

plugins = 'OblivionRemastered/Binaries/Win64/OBSE/Plugins'
# Vortex's root installer skips files without a filename extension.
docs = {
    'LICENSE.txt': 'LICENSE',
    'EXCEPTIONS.txt': 'EXCEPTIONS',
    'NOTICE.md': 'NOTICE.md',
    'THIRD_PARTY_NOTICES.md': 'THIRD_PARTY_NOTICES.md',
}
files = {
    f'{plugins}/ImprovedWheelMenu.dll': 'build/windows/x64/releasedbg/ImprovedWheelMenu.dll',
    f'{plugins}/ImprovedWheelMenu.ini': 'local/ImprovedWheelMenu.ini',
    **{f'{plugins}/TwinWheels/{name}': src for name, src in docs.items()},
}

binary = 'TwinWheels-windows-x64.zip'
with ZipFile(binary, 'w', compression=ZIP_DEFLATED) as archive:
    for dest, src in files.items():
        archive.write(src, dest)

with ZipFile(binary) as archive:
    if set(archive.namelist()) != files.keys():
        raise ValueError('Unexpected files in the install ZIP')
    for dest, src in files.items():
        if not archive.getinfo(dest).file_size or archive.read(dest) != Path(src).read_bytes():
            raise ValueError(f'Invalid packaged file: {dest}')

if os.environ.get('TWIN_WHEELS_VERSION'):
    tracked = subprocess.check_output(['git', 'ls-files', '-z', '--recurse-submodules'])
    sources = tracked.decode().rstrip('\0').split('\0')
    for submodule in ('lib/commonlibob64', 'lib/commonlibob64/lib/commonlib-shared'):
        if f'{submodule}/xmake.lua' not in sources:
            raise ValueError(f'Missing dependency: {submodule}')
    with ZipFile('TwinWheels-source.zip', 'w', compression=ZIP_DEFLATED) as archive:
        for path in sources:
            archive.write(path, 'TwinWheels/' + path)
