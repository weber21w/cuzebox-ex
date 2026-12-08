#!/usr/bin/env python3
"""Package a new main browser runtime while retaining a supplied website snapshot.

This does not deploy. Supply the current public try/ directory as --base-site;
game-specific runtimes and frontend assets are copied unchanged. The output
must not exist. Build TSYS=emscripten and commit reviewed sources first.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base-site', type=Path, required=True)
    parser.add_argument('--build', type=Path, default=Path('_obj_/emscripten'))
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--release', required=True)
    args = parser.parse_args()
    if not re.fullmatch(r'[a-zA-Z0-9_-]+', args.release):
        parser.error('release must contain only letters, numbers, underscores and hyphens')
    root = Path(__file__).resolve().parents[1]
    def git(*command):
        return subprocess.check_output(['git', '-C', str(root), *command])
    if git('status', '--porcelain', '--untracked-files=normal').strip():
        parser.error('review and commit source changes before packaging')
    if args.output.exists():
        parser.error('output must be a fresh directory')
    old = json.loads((args.base_site / 'build.json').read_text())
    assets = root / 'packaging/uzenet'
    # A different frontend must be reconciled before packaging, never overwritten.
    for name in ('index.html', 'sd-files.js', 'library.js', 'audio.js'):
        if (args.base_site / name).read_bytes() != (assets / name).read_bytes():
            parser.error('base frontend differs from reviewed snapshot: ' + name)
    frontend = old['active_frontend']
    if (args.base_site / frontend).read_bytes() != (assets / 'uzenet-audio47-20261207.js').read_bytes():
        parser.error('base network frontend differs from reviewed snapshot')
    js = (args.build / 'cuzebox.js').read_text()
    if js.count('"cuzebox.wasm"') != 1:
        parser.error('unexpected WASM loader; review runtime naming')
    runtime = 'cuzebox-' + args.release
    net = 'uzenet-' + args.release + '.js'
    index = (assets / 'index.html').read_text()
    assert index.count(old['active_browser']) == 1
    assert index.count(frontend) == 1
    index = index.replace(old['active_browser'], runtime + '.js').replace(frontend, net)
    shutil.copytree(args.base_site, args.output)
    previous_source = 'source-base-' + hashlib.sha256(
        (args.base_site / 'source.tar.gz').read_bytes()).hexdigest()[:16] + '.tar.gz'
    shutil.copyfile(args.base_site / 'source.tar.gz', args.output / previous_source)
    (args.output / (runtime + '.js')).write_text(js.replace('"cuzebox.wasm"', '"' + runtime + '.wasm"'))
    shutil.copyfile(args.build / 'cuzebox.wasm', args.output / (runtime + '.wasm'))
    shutil.copyfile(assets / 'uzenet-audio47-20261207.js', args.output / net)
    (args.output / 'index.html').write_text(index)
    # Tracked source only: no object files, local fixtures, credentials or backups.
    subprocess.run(['git', '-C', str(root), 'archive', '--format=tar.gz',
                    '--prefix=cuzebox-ex/', '-o', str((args.output / 'source.tar.gz').resolve()),
                    'HEAD'], check=True)
    manifest = dict(old)
    manifest['base_build_provenance'] = {key: manifest.pop(key) for key in (
        'base_source_sha256', 'base_wasm_reproduced_exactly', 'audio_source_commit',
        'changed_emulator_files') if key in manifest}
    manifest.update(revision=git('rev-parse', 'HEAD').decode().strip(),
                    release=args.release, active_browser=runtime + '.js', active_frontend=net,
                    base_release=old.get('release'),
                    retained_base_source=previous_source,
                    retained_features=old.get('features', []))
    manifest['features'] = list(dict.fromkeys(old.get('features', []) + [
        'github-main-e88b4b2-sd-input-data-paths-v1',
        'timer2-normal-mode-overflow-v1', 'full-width-hires-filters-v1',
        'scanline-12-percent-v1', 'timer1-sbi-cbi-flags-v1',
        'uzenet-stream-recovery-direct-proofs-v1', 'esp-at-packet-deadline-v1']))
    # Retain historical hashes for assets outside this snapshot, refresh present files.
    hashes = dict(old.get('sha256', {}))
    for file in sorted(args.output.iterdir()):
        if file.is_file() and file.name != 'build.json':
            hashes[file.name] = hashlib.sha256(file.read_bytes()).hexdigest()
    manifest['sha256'] = hashes
    manifest['retained_runtime_files'] = [p.name for p in sorted(args.base_site.iterdir())
        if p.is_file() and p.suffix in ('.js', '.wasm')]
    (args.output / 'build.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(json.dumps({'output': str(args.output), 'revision': manifest['revision'],
                      'active_browser': manifest['active_browser']}, indent=2))


if __name__ == '__main__':
    main()
