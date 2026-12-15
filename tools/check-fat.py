#!/usr/bin/env python3
"""
Checks the FAT32 or FAT16 filesystem on a disk image, as a file system
checker would, without changing it. Written apart from SIXTYFOUR OS's own
FAT code, to check what that code writes.

    python tools/check-fat.py IMAGE [--list] [--expect FILE]

The image may have a GPT or MBR partition table (the first partition is
checked) or none. Checked:
  - the boot sector's layout; the FATs are copies of each other
  - every directory: "." and ".." point where they should, long names are
    whole and match their short entry, no name is there twice, no deleted
    entry is left as a stray long-name piece
  - every chain: valid clusters, no loops, no cluster used twice, as many
    clusters as the size needs (files) or at least one (directories)
  - no lost clusters: in use in the FAT but in no chain
  - the FSInfo sector's free count and next-free hint, if set (FAT32)

--list prints every file as "PATH SIZE HASH" (HASH: FNV-1a, 32-bit, in hex),
directories as "PATH/". --expect compares that list of files with FILE, a
file with lines in the same form: the image must hold exactly those files.

Exit code 0 if no problems were found.
"""
import argparse
import struct
import sys

END_OF_CHAIN = 0x0FFFFFF8
ATTR_LONG_NAME = 0x0F
ATTR_VOLUME = 0x08
ATTR_DIRECTORY = 0x10


def fnv1a(data):
    h = 0x811C9DC5
    for b in data:
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def is_fat_boot(sector):
    """A FAT boot sector: a jump first, and a FAT size (16-bit at 22 or 32-bit at 36)."""
    return len(sector) >= 512 and sector[510:512] == b'\x55\xAA' and sector[0] in (0xEB, 0xE9) \
        and (struct.unpack_from('<H', sector, 22)[0] != 0
             or struct.unpack_from('<I', sector, 36)[0] != 0)


def find_partition(img):
    """Byte offset of the filesystem: no table, MBR, or GPT."""
    if is_fat_boot(img[0:512]):
        return 0
    if img[510:512] != b'\x55\xAA':
        sys.exit('no partition table and no boot sector')
    kind = img[446 + 4]
    if kind == 0xEE:
        for ss in (512, 4096):
            if img[ss:ss + 8] == b'EFI PART':
                table = struct.unpack_from('<Q', img, ss + 72)[0]
                first = struct.unpack_from('<Q', img, table * ss + 32)[0]
                return first * ss
        sys.exit('protective MBR without a GPT')
    start = struct.unpack_from('<I', img, 446 + 8)[0]
    for ss in (512, 4096):
        if is_fat_boot(img[start * ss:start * ss + 512]):
            return start * ss
    sys.exit('first partition holds no FAT filesystem')


class Checker:
    def __init__(self, img, base):
        self.img, self.base, self.problems = img, base, []
        b = img[base:base + 512]
        u16 = lambda at: struct.unpack_from('<H', b, at)[0]
        u32 = lambda at: struct.unpack_from('<I', b, at)[0]
        self.ss, self.spc, self.reserved, self.fats = u16(11), b[13], u16(14), b[16]
        total = u16(19) or u32(32)
        # FAT16 has a 16-bit FAT size and a fixed top directory area; FAT32
        # has neither, and the top directory's cluster, flags and FSInfo.
        self.fat16 = u16(22) != 0
        self.fat_size = u16(22) if self.fat16 else u32(36)
        root_sectors = (u16(17) * 32 + self.ss - 1) // self.ss
        self.root_area = base + (self.reserved + self.fats * self.fat_size) * self.ss
        self.root_bytes = u16(17) * 32
        self.flags = 0 if self.fat16 else u16(40)
        self.root = 0 if self.fat16 else u32(44)
        self.fsinfo = 0 if self.fat16 else u16(48)
        self.cb = self.ss * self.spc
        meta = self.reserved + self.fats * self.fat_size + root_sectors
        self.count = (total - meta) // self.spc
        if self.fat16 and not 4085 <= self.count < 65525:
            self.problem('%d clusters is not FAT16' % self.count)
        self.data = base + meta * self.ss
        self.fat = self.read_fat(self.active_fat())
        self.owner = {}  # cluster -> path that uses it
        self.files = []  # (path, size, hash)
        self.dirs = []

    def problem(self, text):
        self.problems.append(text)

    def active_fat(self):
        return self.flags & 0x0F if self.flags & 0x80 else 0

    def read_fat(self, n):
        """FAT n's entries; FAT16's end markers read as FAT32's."""
        start = self.base + (self.reserved + n * self.fat_size) * self.ss
        if self.fat16:
            raw = self.img[start:start + (self.count + 2) * 2]
            return [e | 0x0FFF0000 if e >= 0xFFF0 else e
                    for e in struct.unpack_from('<%dH' % (self.count + 2), raw)]
        raw = self.img[start:start + (self.count + 2) * 4]
        return [e & 0x0FFFFFFF for e in struct.unpack_from('<%dI' % (self.count + 2), raw)]

    def check_fat_copies(self):
        if self.flags & 0x80:
            return
        for n in range(1, self.fats):
            if self.read_fat(n)[2:] != self.fat[2:]:
                self.problem('FAT %d differs from FAT 0' % n)

    def valid(self, c):
        return 2 <= c < self.count + 2

    def chain(self, first, path):
        """The clusters of a chain, claimed for path."""
        clusters, c = [], first
        while True:
            if not self.valid(c):
                self.problem('%s: invalid cluster %#x in chain' % (path, c))
                return clusters
            if c in self.owner:
                self.problem('%s: cluster %d already used by %s' % (path, c, self.owner[c]))
                return clusters
            if self.fat[c] == 0:
                self.problem('%s: cluster %d is marked free' % (path, c))
            self.owner[c] = path
            clusters.append(c)
            nxt = self.fat[c]
            if nxt >= END_OF_CHAIN:
                return clusters
            c = nxt

    def cluster(self, c):
        at = self.data + (c - 2) * self.cb
        return self.img[at:at + self.cb]

    def file_data(self, clusters, size):
        return b''.join(self.cluster(c) for c in clusters)[:size]

    def entries(self, raw, path):
        """(name, short, attributes, first, size) of each entry; checks long names."""
        out, pieces = [], []
        for off in range(0, len(raw), 32):
            e = raw[off:off + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5:
                if pieces:
                    self.problem('%s: long name cut off by a deleted entry' % path)
                pieces = []
                continue
            if e[11] & 0x3F == ATTR_LONG_NAME:
                pieces.append(e)
                continue
            name = self.long_name(pieces, e, path) if pieces else None
            pieces = []
            short = e[0:11]
            high = 0 if self.fat16 else struct.unpack_from('<H', e, 20)[0]
            first = high << 16 | struct.unpack_from('<H', e, 26)[0]
            size = struct.unpack_from('<I', e, 28)[0]
            if name is None:
                base, ext = short[0:8].rstrip(b' ').decode('latin-1'), short[8:11].rstrip(b' ').decode('latin-1')
                name = base + ('.' + ext if ext else '')
            out.append((name, short, e[11], first, size))
        if pieces:
            self.problem('%s: long name without its short entry' % path)
        return out

    def long_name(self, pieces, short_entry, path):
        s = 0
        for b in short_entry[0:11]:
            s = (((s & 1) << 7) + (s >> 1) + b) & 0xFF
        n = len(pieces)
        for i, p in enumerate(pieces):
            seq = p[0] & 0x1F
            if seq != n - i or bool(p[0] & 0x40) != (i == 0) or p[13] != s:
                self.problem('%s: broken long name before %r' % (path, short_entry[0:11]))
                return None
        chars = b''
        for p in reversed(pieces):
            chars += p[1:11] + p[14:26] + p[28:32]
        text = chars.decode('utf-16-le')
        return text.split('\x00')[0]

    def walk(self, first, path, parent):
        if not path and self.fat16:     # the top directory's fixed area
            raw = self.img[self.root_area:self.root_area + self.root_bytes]
        else:
            raw = b''.join(self.cluster(c) for c in self.chain(first, path or '/'))
        entries = self.entries(raw, path or '/')
        seen_names, seen_shorts = set(), set()
        for i, (name, short, attrs, first_c, size) in enumerate(entries):
            if attrs & ATTR_VOLUME:
                continue
            if name in ('.', '..'):
                self.check_dot(path, i, name, first_c, first, parent)
                continue
            if name.upper() in seen_names or short in seen_shorts:
                self.problem('%s: %s is there twice' % (path or '/', name))
            seen_names.add(name.upper())
            seen_shorts.add(short)
            full = path + '/' + name
            if attrs & ATTR_DIRECTORY:
                self.dirs.append(full)
                if not self.valid(first_c):
                    self.problem('%s: directory without a cluster' % full)
                    continue
                self.walk(first_c, full, first)
            else:
                self.check_file(full, first_c, size)

    def check_dot(self, path, index, name, cluster, own, parent):
        if not path:
            self.problem('top directory holds %s' % name)
            return
        want = own if name == '.' else (0 if parent == self.root else parent)
        if index != (0 if name == '.' else 1) or cluster != want:
            self.problem('%s: %s points to %d, not %d' % (path, name, cluster, want))

    def check_file(self, path, first, size):
        if size == 0:
            if first != 0:
                self.chain(first, path)
                self.problem('%s: empty file with clusters' % path)
            self.files.append((path, 0, fnv1a(b'')))
            return
        clusters = self.chain(first, path)
        need = (size + self.cb - 1) // self.cb
        if len(clusters) != need:
            self.problem('%s: %d clusters for %d bytes (needs %d)' % (path, len(clusters), size, need))
        self.files.append((path, size, fnv1a(self.file_data(clusters, size))))

    def check_lost_and_free(self):
        used = [c for c in range(2, self.count + 2) if self.fat[c] != 0]
        lost = [c for c in used if c not in self.owner]
        if lost:
            self.problem('%d lost clusters (first: %d)' % (len(lost), lost[0]))
        free = self.count - len(used)
        if not self.fsinfo:
            return free
        at = self.base + self.fsinfo * self.ss
        hint_free, hint_next = struct.unpack_from('<II', self.img, at + 488)
        if hint_free != 0xFFFFFFFF and hint_free != free:
            self.problem('FSInfo says %d free clusters, there are %d' % (hint_free, free))
        if hint_next != 0xFFFFFFFF and not self.valid(hint_next):
            self.problem('FSInfo next free %#x is not a cluster' % hint_next)
        return free

    def run(self):
        if not self.fat16 and not self.valid(self.root):
            self.problem('root cluster %d is invalid' % self.root)
            return 0
        self.check_fat_copies()
        self.walk(self.root, '', 0)
        return self.check_lost_and_free()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('image')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--expect')
    args = ap.parse_args()

    img = open(args.image, 'rb').read()
    checker = Checker(img, find_partition(img))
    free = checker.run()
    if args.list:
        for d in sorted(checker.dirs):
            print(d + '/')
        for path, size, h in sorted(checker.files):
            print('%s %d %08x' % (path, size, h))

    if args.expect:
        want = set()
        for line in open(args.expect, encoding='utf-8'):
            if line.strip():
                path, size, h = line.rsplit(None, 2)
                want.add((path, int(size), int(h, 16)))
        have = set(checker.files)
        for f in sorted(want - have):
            checker.problem('expected %s %d %08x: missing or different' % f)
        for f in sorted(have - want):
            checker.problem('not expected: %s %d %08x' % f)

    for p in checker.problems:
        print('PROBLEM: ' + p)
    print('%s: %d files, %d directories, %d free clusters of %d bytes, %d problems'
          % (args.image, len(checker.files), len(checker.dirs), free, checker.cb,
             len(checker.problems)))
    sys.exit(1 if checker.problems else 0)


if __name__ == '__main__':
    main()
