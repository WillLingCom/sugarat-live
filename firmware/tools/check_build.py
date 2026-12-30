"""Check a standard V3 community app build. Never flash, upload or modify firmware."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys


def require(condition, message):
    if not condition:
        raise SystemExit('CHECK FAILED: ' + message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('project')
    parser.add_argument('version')
    parser.add_argument('--static', action='store_true', help='Inspect build artifacts without compiling host code')
    args = parser.parse_args()
    build = args.build.resolve()
    desc = json.loads((build / 'project_description.json').read_text())
    require(desc['project_name'] == args.project and desc['project_version'] == args.version, 'project/version')
    require(desc['target'] == 'esp32s3', 'target')
    paths = [Path(p) for p in desc['build_component_paths'] if Path(p).name == 'sdgoods_launcher']
    require(len(paths) == 1, f'check launcher component paths {paths}')
    print('SDK', paths[0], flush=True)
    config = (build / 'config/sdkconfig.h').read_text()
    require(re.search(r'^#define CONFIG_(BOOTLOADER_CACHE_32BIT_ADDR_QUAD_FLASH|SPI_FLASH_QUAD_32BIT_ADDR_ENABLE) 1$', config, re.M), '32-bit flash mapping')
    image = (build / (args.project + '.bin')).read_bytes()
    require(image[:1] == b'\xe9' and image[32:36] == bytes.fromhex('3254cdab'), 'application header')
    require(image[48:80].split(b'\0')[0] == args.version.encode(), 'image version')
    require(image[80:112].split(b'\0')[0] == args.project.encode(), 'image project')
    require(b'sc_boot\0' in image and b'SDGOODS_LAUNCHER\0' in image, 'V3 strings')
    linker = (build / (args.project + '.map')).read_text()
    for symbol in ['sdgoods_device_is_managed_app', 'sdgoods_return_to_launcher', 'sdgoods_cc_open']:
        require(re.search(r'^' + symbol + r'\s+[^\n]*libsdgoods_launcher\.a', linker, re.M), symbol)
    if 'v3_managed_app' not in linker:
        print('REVIEW: no standalone v3_managed_app symbol. Check inlining and SDK source.', flush=True)
    if args.static:
        print('PASS Sugarat static checks (exit simulation pending)', args.project, args.version)
        return
    subprocess.run([sys.executable, str(Path(__file__).with_name('check_exit.py')), str(paths[0])], check=True)
    print('PASS standard build checks', args.project, args.version, len(image), hashlib.sha256(image).hexdigest())


if __name__ == '__main__':
    main()
