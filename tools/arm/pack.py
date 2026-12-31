#!/usr/bin/env python3
"""pack.py DATA OUT.zip -- the folder to copy to the console: the program, its data (the folder the AGSP Game Tool or tools/wadtool made),
doom64.ini and README.txt. The data is the ROM's: for the owner of that ROM only, never to be shared or committed."""
import os, sys, time, zipfile
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.join(here, '..', '..')
name = 'Doom 64'
data, out = sys.argv[1:3]
files = [(os.path.join(root, 'build/arm/doom64.arm'), name + '.arm'), (os.path.join(here, 'package/README.txt'), 'README.txt'), (os.path.join(here, 'package/doom64.ini'), 'doom64.ini')]
for d, _, fs in sorted(os.walk(data)):
    for f in sorted(fs):
        r = os.path.relpath(os.path.join(d, f), data).replace(os.sep, '/')
        if r == 'bump.wad' or r.endswith('_nrm.cmp') or not os.path.getsize(os.path.join(d, f)): continue      # the bump maps are for the Dreamcast
        files.append((os.path.join(d, f), 'data/' + r))
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for src, dst in files:
        i = zipfile.ZipInfo(name + '/' + dst, time.localtime(os.path.getmtime(src))[:6]); i.compress_type = zipfile.ZIP_DEFLATED
        i.external_attr = (0o755 if dst.endswith('.arm') else 0o644) << 16
        z.writestr(i, open(src, 'rb').read())
print(out, os.path.getsize(out), 'bytes,', len(files), 'files')
