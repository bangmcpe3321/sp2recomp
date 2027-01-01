"""Prepare one local retail-US archive event as a read-only BCAT input directory.

Does not download, activate or retime festivals. Never modifies the source event.
"""
import argparse
from pathlib import Path
import shutil
import stat
import tempfile


def unlinked(path):
    info = path.lstat()
    return not (stat.S_ISLNK(info.st_mode) or
                getattr(info, 'st_file_attributes', 0) & 0x400)  # Windows reparse point


def prepare(source, destination):
    source, destination = Path(source).absolute(), Path(destination).absolute()
    if not unlinked(source) or not source.is_dir():
        raise ValueError('Select an ordinary retail-US event directory, not a link.')
    if destination.exists() or destination.is_symlink():
        raise FileExistsError(f'Destination already exists: {destination}')
    if not destination.parent.is_dir():
        raise ValueError('Destination parent must already exist.')
    if destination.resolve().is_relative_to(source.resolve()):
        raise ValueError('Destination must be outside the source event directory.')
    files = sorted(source.iterdir())
    required = {'Festival.byaml', 'HapTexture.bfres', 'IconTexture.bfres', 'PanelTexture.bfres'}
    if not required.issubset({path.name for path in files}):
        raise ValueError('Event must include Festival.byaml and all three texture resources.')
    for path in files:
        known = (path.name in required or path.name == 'Grf_Deli_Fes.Nin_NX_NVN.szs' or
                 (path.name.startswith('Fld_Deli_Octa') and path.suffix in ('.szs', '.bprm')))
        if not known or not unlinked(path) or not path.is_file() or path.stat().st_size == 0:
            raise ValueError(f'Unsupported, linked or empty event entry: {path.name}')
        if len(path.name) > 31 or any(not (c.isascii() and (c.isalnum() or c in '_.')) for c in path.name):
            raise ValueError(f'Invalid BCAT file name: {path.name}')
    with (source / 'Festival.byaml').open('rb') as file:
        header = file.read(16)
    if len(header) != 16 or header[:4] != b'YB\x02\x00':
        raise ValueError('Expected a little-endian BYAML v2 Festival.byaml.')
    # Stage beside the destination; a failed copy never exposes a partial delivery root.
    with tempfile.TemporaryDirectory(prefix='.splatfest-', dir=destination.parent) as temporary:
        staging = Path(temporary) / 'delivery'
        data = staging / 'fesdata'
        data.mkdir(parents=True)
        for path in files:
            shutil.copyfile(path, data / path.name)
        if destination.exists() or destination.is_symlink():
            raise FileExistsError(f'Destination already exists: {destination}')
        staging.rename(destination)
    return destination


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('event', type=Path, help='Extracted retail Splatoon 2 US event directory')
    parser.add_argument('destination', type=Path, help='New BCAT root; must not exist')
    arguments = parser.parse_args()
    try:
        result = prepare(arguments.event, arguments.destination)
    except (OSError, ValueError) as error:
        parser.exit(1, f'{error}\n')
    print(f'Prepared unchanged local files: {result}')
    print(f'NX_BCAT_ROOT={result}')
    print('No event activation, time changes, game launch or bot support.')
