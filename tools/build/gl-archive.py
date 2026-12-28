#!/usr/bin/env python3
# MPL-2.0: https://mozilla.org/MPL/2.0/
"""The tar archive the firmware's user-level host takes: the program as "init" and the files it sees.
Usage: archive.py out.tar path=file ... path->target ... path@major:minor ...   (file, symbolic link, device node)
Directories on the way to every path are added, as the host wants them."""
import io, os, sys, tarfile

out, specs = sys.argv[1], sys.argv[2:]
done = set()
with tarfile.open(out, 'w', format=tarfile.USTAR_FORMAT) as tar:
    def entry(name, kind, **more):
        parts = name.strip('/').split('/')
        for i in range(1, len(parts)):
            d = '/'.join(parts[:i])
            if d not in done:
                done.add(d)
                t = tarfile.TarInfo(d); t.type = tarfile.DIRTYPE; t.mode = 0o755; tar.addfile(t)
        t = tarfile.TarInfo('/'.join(parts)); t.type = kind; t.mode = 0o755
        data = more.pop('data', None)
        for k, v in more.items(): setattr(t, k, v)
        if data is not None: t.size = len(data)
        tar.addfile(t, io.BytesIO(data) if data is not None else None)
        done.add('/'.join(parts))
    for spec in specs:
        if '->' in spec:
            name, target = spec.split('->', 1); entry(name, tarfile.SYMTYPE, linkname=target)
        elif '@' in spec:
            name, numbers = spec.split('@', 1); major, minor = map(int, numbers.split(':'))
            entry(name, tarfile.CHRTYPE, devmajor=major, devminor=minor)
        else:
            name, path = spec.split('=', 1); entry(name, tarfile.REGTYPE, data=open(os.path.realpath(path), 'rb').read())
