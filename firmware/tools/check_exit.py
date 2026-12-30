"""Compile the selected Sugarat SDK exit functions on the host using simulated partitions."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def function(source, signature):
    """Extract one top-level C function from the supported SDK layout."""
    if signature not in source:
        raise SystemExit(f'Unsupported or old SDK, inspect manually. Missing {signature}')
    start = source.index(signature)
    return source[start:source.index('\n}', start) + 2] + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('component', type=Path, help='The sdgoods_launcher directory used by the build')
    args = parser.parse_args()
    src = args.component / 'src'
    mode = (src / 'device_mode.c').read_text()
    slots = (src / 'slot_manifest.c').read_text()
    code = ''.join(function(mode, signature) for signature in [
        'static bool running_is_factory(', 'static bool desc_is_launcher(',
        'static bool v3_managed_app(', 'static bool launcher_available(',
        'bool sdgoods_device_is_managed_app('])
    for signature in ['esp_err_t sdgoods_launcher_launch_slot(', 'esp_err_t sdgoods_launcher_return_to_launcher(']:
        code += function(slots, signature)
    code += function(mode, 'bool sdgoods_multi_app_exit_to_launcher(')
    code += function((src / 'app_sdk.c').read_text(), 'esp_err_t sdgoods_return_to_launcher(')
    template = Path(__file__).with_name('exit_test.c.in').read_text()
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        test = root / 'test.c'
        test.write_text(template.replace('/* SDK */', code))
        subprocess.run(['cc', '-std=c11', '-Werror', str(test), '-o', str(root / 'test')], check=True)
        subprocess.run([str(root / 'test')], check=True, timeout=10)


if __name__ == '__main__':
    main()
