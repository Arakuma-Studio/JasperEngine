#!/usr/bin/env python3
"""Copies a cache volume's most recently used entries into a lane's Actions-cache seed (trim.sh).

    python3 -I .github/actions/ccache-save/seed.py <cache dir> <seed dir> <cap in bytes>

A hit refreshes an entry's mtime, so the newest files are this run's working set, then what the runs before
it used; the copy ends at the first file that would go over the cap. The volume is only read. ccache counts
the copy itself (`ccache --cleanup`): its stats files stay behind. Prints "<copied> of the volume's <all>
files (<MB> MB)" and exits 1 when there is nothing to copy.
"""

import os
import shutil
import sys


def entries(cache):
    """(mtime, size, path relative to cache) of each entry: ccache's are in 16 subdirectories, 0 to f."""
    for top in "0123456789abcdef":
        for folder, _, names in os.walk(os.path.join(cache, top)):
            for name in names:
                if name in ("stats", "CACHEDIR.TAG") or name.endswith(".lock") or ".tmp." in name:
                    continue
                path = os.path.join(folder, name)
                info = os.stat(path)
                yield info.st_mtime_ns, info.st_size, os.path.relpath(path, cache)


def main():
    cache, seed, cap = sys.argv[1], sys.argv[2], int(sys.argv[3])
    found = sorted(entries(cache), reverse=True)
    copied = size = 0
    for _, bytes_, path in found:
        if size + bytes_ > cap:
            break
        target = os.path.join(seed, path)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copy2(os.path.join(cache, path), target)
        copied += 1
        size += bytes_
    print(f"{copied} of the volume's {len(found)} files ({size // 1000000} MB)")
    return 0 if copied else 1


if __name__ == "__main__":
    sys.exit(main())
