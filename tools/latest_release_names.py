"""Add version-less copies of a release's packages, for links that always get the latest release.

    python3 tools/latest_release_names.py RELEASE_DIR TAG

For every CUEX-<TAG>-<rest> in RELEASE_DIR this writes CUEX-<rest> beside it
(CUEX-v2026.12.12-windows-x86_64.zip -> CUEX-windows-x86_64.zip), so

    https://github.com/weber21w/cuzebox-ex/releases/latest/download/CUEX-windows-x86_64.zip

always downloads the newest published release. Each SHA256SUMS copy lists the
version-less names, so `sha256sum -c` works on the version-less downloads.
"""
from pathlib import Path
import shutil, sys


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__)
    folder, tag = Path(argv[1]), argv[2]
    prefix = 'CUEX-' + tag + '-'
    renames = {p.name: 'CUEX-' + p.name[len(prefix):]
               for p in sorted(folder.iterdir()) if p.is_file() and p.name.startswith(prefix)}
    if not renames:
        sys.exit('no ' + prefix + '* files in ' + str(folder))
    for old, new in renames.items():
        if (folder / new).exists():
            sys.exit(new + ' already exists in ' + str(folder))
    for old, new in renames.items():
        src, dst = folder / old, folder / new
        if old.endswith('SHA256SUMS.txt'):
            lines = []
            for line in src.read_text().splitlines():
                if not line.strip():
                    continue
                digest, name = line.split(None, 1)
                star = '*' if name.startswith('*') else ''
                name = name.lstrip('*')
                lines.append(digest + '  ' + star + renames.get(name, name) + '\n')
            dst.write_text(''.join(lines), newline='\n')
        else:
            shutil.copy2(src, dst)
        print(old + ' -> ' + new)


if __name__ == '__main__':
    main(sys.argv)
