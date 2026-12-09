#!/usr/bin/env python3
"""
Runs clang's static analyser (clang --analyze) over every .c file under a
directory, several files at a time, and prints what it finds: the warning
and the path through the code that leads to it.

    python -I tools/analyze.py CLANG SRC [CLANG FLAGS...]

The flags are given to every file, e.g. --target=x86_64-unknown-none-elf
-ffreestanding -I src. Exit code 0 when nothing was found, 1 otherwise.
"""
import concurrent.futures
import os
import subprocess
import sys


def analyze(clang, flags, path):
    """Analyses one file; returns clang's messages, empty if none."""
    result = subprocess.run(
        [clang, '--analyze', '-Xclang', '-analyzer-output=text', '-o', os.devnull]
        + flags + [path],
        capture_output=True, text=True)
    return result.stderr if result.returncode == 0 else result.stderr or 'clang failed'


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    clang, src, flags = sys.argv[1], sys.argv[2], sys.argv[3:]
    files = sorted(os.path.join(d, f) for d, _, names in os.walk(src)
                   for f in names if f.endswith('.c'))

    # The largest files take the longest: start them first.
    files.sort(key=os.path.getsize, reverse=True)
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        messages = list(pool.map(lambda p: analyze(clang, flags, p), files))

    found = [m for m in messages if m.strip()]
    for m in found:
        print(m, end='' if m.endswith('\n') else '\n')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
