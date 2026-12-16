"""Package the fixed Turnip build with the 20261215 installer and Zink binaries."""
import argparse
import hashlib
import zipfile
from pathlib import Path

BASE_SHA256 = '588232f3fff84fb51b7e04dfa3acade5aca8124c97bb00fae62400a8e174d315'
PREFIX = 'mesa-turnip-26.3.1-8280xp-arm64x/'
SCRIPTS = Path(__file__).resolve().parent


def package(base, build, dest):
    if hashlib.sha256(base.read_bytes()).hexdigest() != BASE_SHA256:
        raise ValueError('Expected the original 20261215 GitHub release ZIP')
    replacements = {
        PREFIX + 'turnip/vulkan/vulkan_freedreno.dll': build / 'vulkan_freedreno.dll',
        PREFIX + 'turnip/vulkan/turnip_icd.json': build / 'turnip_icd.json',
        PREFIX + 'toolbox/Turnip_8cx_Toolbox.ps1': SCRIPTS / 'Turnip_8cx_Toolbox.ps1',
        PREFIX + 'turnip/vulkan/run-with-turnip.cmd': SCRIPTS / 'run-with-turnip.cmd',
        PREFIX + 'turnip/vulkan/run-with-turnip-turbo.cmd': SCRIPTS / 'run-with-turnip-turbo.cmd',
    }
    with zipfile.ZipFile(base) as src:
        if not replacements.keys() <= set(src.namelist()):
            raise ValueError('Unexpected installer layout')
        contents = {n: replacements[n].read_bytes() if n in replacements else src.read(n)
                    for n in src.namelist()}
    with zipfile.ZipFile(dest, 'x', compression=zipfile.ZIP_DEFLATED) as archive:
        for name, data in contents.items():
            archive.writestr(name, data)
    with zipfile.ZipFile(dest) as archive:
        for name, data in contents.items():
            if archive.read(name) != data:
                raise ValueError(f'Archive mismatch: {name}')
    print(hashlib.sha256(dest.read_bytes()).hexdigest(), dest.name)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('base', type=Path, help='20261215 release ZIP')
    parser.add_argument('build', type=Path, help='turnip-arm64x output directory')
    parser.add_argument('dest', type=Path, help='new ZIP path')
    args = parser.parse_args()
    package(args.base, args.build, args.dest)
