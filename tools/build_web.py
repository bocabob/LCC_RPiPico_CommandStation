#!/usr/bin/env python3
"""Checks that the station's web page compiled into the firmware is web/index.html (Phase 17b).

The page (web/index.html) is served gzipped from a byte array, src/web/web_page_gz.h, which is
GENERATED from it and must never be hand-edited. Nothing fails to compile when the two drift, and
a stale array is silent on the bench: the station serves the old page. Run this after ANY change
to web/index.html:

    py tools/build_web.py              (check only)
    py tools/build_web.py --fix-array  (first rewrite src/web/web_page_gz.h from the page, then check)

The gzip is reproducible (LF line ends, no file name, time 0, level 9), so the same page always
gives the same array, and the check is a comparison of the header this script would write with the
one in the tree (line ends aside).

Exit status is 0 when they agree, 1 otherwise.
"""

import gzip
import hashlib
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PAGE = ROOT / 'web' / 'index.html'
HEADER = ROOT / 'src' / 'web' / 'web_page_gz.h'

BYTES_PER_LINE = 16


def generate() -> str:

    # LF line ends whatever the checkout has (git's autocrlf gives CRLF on Windows), so every
    # checkout of the same page gives the same array.
    page = PAGE.read_bytes().replace(b'\r\n', b'\n')
    packed = gzip.compress(page, compresslevel=9, mtime=0)
    digest = hashlib.sha256(page).hexdigest()

    rows = []
    for i in range(0, len(packed), BYTES_PER_LINE):
        rows.append('    ' + ', '.join(f'0x{b:02X}' for b in packed[i:i + BYTES_PER_LINE]) + ',')

    return '\n'.join([
        '/*',
        ' * web_page_gz.h -- the station\'s web page, gzipped (Phase 17b). GENERATED from web/index.html by',
        ' * tools/build_web.py --fix-array: never edit it by hand. Served by callbacks_web.cpp as GET /.',
        ' *',
        f' * web/index.html: {len(page)} bytes, sha256 {digest}',
        f' * gzipped: {len(packed)} bytes',
        ' */',
        '',
        '#ifndef __WEB_PAGE_GZ__',
        '#define __WEB_PAGE_GZ__',
        '',
        '#include <stdint.h>',
        '',
        'static const uint8_t WEB_PAGE_GZ[] = {',
        *rows,
        '};',
        '',
        '#endif /* __WEB_PAGE_GZ__ */',
        '',
    ])


wanted = generate()

if '--fix-array' in sys.argv:
    HEADER.parent.mkdir(parents=True, exist_ok=True)
    HEADER.write_text(wanted, encoding='ascii', newline='\n')
    print(f'wrote {HEADER.relative_to(ROOT)}')

current = HEADER.read_text(encoding='ascii') if HEADER.exists() else ''

if current.replace('\r\n', '\n') == wanted:
    print(f'OK    {HEADER.relative_to(ROOT)} is web/index.html, gzipped')
    sys.exit(0)

print(f'FAIL  {HEADER.relative_to(ROOT)} is not web/index.html as it stands')
print('      regenerate: py tools/build_web.py --fix-array')
sys.exit(1)
