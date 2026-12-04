"""Builds a disk image with one FAT32 partition, filled from a folder.

    python tools/make-disk.py OUT.img --from FOLDER [--from FOLDER ...] [--size 64M] [--label NAME]
                              [--table gpt|mbr|none] [--sector 512|4096]

For testing SIXTYFOUR OS's drive support in QEMU, as an NVMe drive:

    python tools/qemu-test.py --qemu-args "-drive file=OUT.img,if=none,id=d0,format=raw
                                           -device nvme,serial=sixtyfour,drive=d0"

Files and folders keep their long names. On Windows, the hidden and system
attributes are copied. Test options: --fragment interleaves the clusters of
the files in each folder (so no file is contiguous); --no-free-hint leaves
the free-cluster count unknown, so it has to be counted.
"""
import argparse
import os
import stat
import struct
import sys
import uuid
import zlib

ATTR_HIDDEN, ATTR_SYSTEM, ATTR_VOLUME, ATTR_DIRECTORY, ATTR_ARCHIVE = 0x02, 0x04, 0x08, 0x10, 0x20
ATTR_LONG_NAME = 0x0F
END_OF_CHAIN = 0x0FFFFFFF
RESERVED_SECTORS = 32
GPT_ENTRIES, GPT_ENTRY_SIZE = 128, 128
BASIC_DATA = uuid.UUID('EBD0A0A2-B9E5-4433-87C0-68B6B72699C7')
DATE = ((2026 - 1980) << 9) | (12 << 5) | 4        # 4 December 2026
SHORT_CHARS = set('ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&\'()-@^_`{}~')


def parse_size(text):
    units = {'K': 1 << 10, 'M': 1 << 20, 'G': 1 << 30}
    if text[-1].upper() in units:
        return int(text[:-1]) * units[text[-1].upper()]
    return int(text)


class Node:
    """A file or folder to put on the disk."""

    def __init__(self, name, path, is_dir, attributes):
        self.name, self.path, self.is_dir, self.attributes = name, path, is_dir, attributes
        self.children = []
        self.size = 0 if is_dir else os.path.getsize(path)
        self.clusters = []
        self.entries = []           # directory entries, for a folder


def read_tree(path, name=''):
    node = Node(name, path, True, ATTR_DIRECTORY)
    for entry in sorted(os.listdir(path)):
        full = os.path.join(path, entry)
        attributes = getattr(os.stat(full), 'st_file_attributes', 0)
        extra = (ATTR_HIDDEN if attributes & stat.FILE_ATTRIBUTE_HIDDEN else 0) | \
                (ATTR_SYSTEM if attributes & stat.FILE_ATTRIBUTE_SYSTEM else 0) \
            if hasattr(stat, 'FILE_ATTRIBUTE_HIDDEN') else 0
        if os.path.isdir(full):
            child = read_tree(full, entry)
            child.attributes |= extra
        else:
            child = Node(entry, full, False, ATTR_ARCHIVE | extra)
        node.children.append(child)
    return node


def is_short_name(name):
    """Whether a name is a valid upper-case 8.3 name, needing no long name."""
    base, dot, ext = name.partition('.')
    return 1 <= len(base) <= 8 and len(ext) <= 3 and '.' not in ext and \
        all(c in SHORT_CHARS for c in base + ext) and (ext or not dot)


def short_name(name, taken):
    """The 11-byte short name for a file name, unique among taken."""
    if is_short_name(name):
        base, _, ext = name.partition('.')
        result = base.ljust(8).encode() + ext.ljust(3).encode()
        taken.add(result)
        return result
    stem, dot, ext = name.rpartition('.')
    if not dot:
        stem, ext = name, ''
    clean = lambda s: ''.join(c for c in s.upper() if c in SHORT_CHARS)
    stem, ext = clean(stem) or 'FILE', clean(ext)[:3]
    for n in range(1, 1000000):
        tail = '~%d' % n
        result = (stem[:8 - len(tail)] + tail).ljust(8).encode() + ext.ljust(3).encode()
        if result not in taken:
            taken.add(result)
            return result
    raise ValueError('too many similar names')


def checksum(short):
    s = 0
    for b in short:
        s = (((s & 1) << 7) + (s >> 1) + b) & 0xFF
    return s


def long_name_entries(name, short):
    units = list(name.encode('utf-16-le'))
    chars = [units[i] | units[i + 1] << 8 for i in range(0, len(units), 2)]
    if len(chars) > 255:
        raise ValueError('name too long: ' + name)
    if len(chars) % 13:
        chars.append(0)
        chars += [0xFFFF] * (-len(chars) % 13)
    pieces = [chars[i:i + 13] for i in range(0, len(chars), 13)]
    entries = []
    for seq in range(len(pieces), 0, -1):
        p = pieces[seq - 1]
        e = bytearray(32)
        e[0] = seq | (0x40 if seq == len(pieces) else 0)
        struct.pack_into('<5H', e, 1, *p[0:5])
        e[11], e[13] = ATTR_LONG_NAME, checksum(short)
        struct.pack_into('<6H', e, 14, *p[5:11])
        struct.pack_into('<2H', e, 28, *p[11:13])
        entries.append(bytes(e))
    return entries


def short_entry(short, attributes, cluster, size):
    e = bytearray(32)
    e[0:11] = short
    e[11] = attributes
    struct.pack_into('<HHH', e, 14, 0, DATE, DATE)
    struct.pack_into('<H', e, 20, cluster >> 16)
    struct.pack_into('<HH', e, 22, 0, DATE)
    struct.pack_into('<HI', e, 26, cluster & 0xFFFF, size)
    return bytes(e)


class Fat32:
    def __init__(self, sectors, sector_size, cluster_size):
        self.ss = sector_size
        self.spc = cluster_size // sector_size
        fat_size = 1
        while True:     # the FAT must cover the clusters that remain after it
            clusters = (sectors - RESERVED_SECTORS - 2 * fat_size) // self.spc
            needed = ((clusters + 2) * 4 + sector_size - 1) // sector_size
            if needed <= fat_size:
                break
            fat_size = needed
        if clusters < 65525:
            sys.exit('too small for FAT32 with %d-byte clusters' % cluster_size)
        self.total, self.fat_size, self.clusters = sectors, fat_size, clusters
        self.fat = [0] * (clusters + 2)
        self.fat[0], self.fat[1] = 0x0FFFFFF8, END_OF_CHAIN
        self.next_free = 2
        self.data = {}

    def cluster_bytes(self):
        return self.ss * self.spc

    def take(self):
        if self.next_free >= self.clusters + 2:
            sys.exit('disk full')
        c = self.next_free
        self.next_free += 1
        return c

    def chain(self, clusters):
        for a, b in zip(clusters, clusters[1:]):
            self.fat[a] = b
        if clusters:
            self.fat[clusters[-1]] = END_OF_CHAIN


def plan_directory(fs, node, label, fragment):
    """Gives a folder its entries' short names and all nodes their clusters."""
    taken = set()
    count = (1 if label else 0) + (0 if node is root else 2)
    names = {}
    for child in node.children:
        short = short_name(child.name, taken)
        names[child] = short
        count += 1 + (0 if is_short_name(child.name) else len(long_name_entries(child.name, short)))
    per_cluster = fs.cluster_bytes() // 32
    if not node.clusters:
        node.clusters = [fs.take() for _ in range(max(1, -(-count // per_cluster)))]
    node.short_names = names

    files = [c for c in node.children if not c.is_dir]
    need = {f: -(-f.size // fs.cluster_bytes()) for f in files}
    if fragment:
        while any(len(f.clusters) < need[f] for f in files):
            for f in files:
                if len(f.clusters) < need[f]:
                    f.clusters.append(fs.take())
    else:
        for f in files:
            f.clusters = [fs.take() for _ in range(need[f])]
    for d in (c for c in node.children if c.is_dir):
        d.clusters = []
        plan_directory(fs, d, None, fragment)


def write_directory(fs, node, parent, label):
    entries = []
    if label:
        entries.append(short_entry(label.upper().ljust(11)[:11].encode(), ATTR_VOLUME, 0, 0))
    if node is not root:
        entries.append(short_entry(b'.          ', ATTR_DIRECTORY, node.clusters[0], 0))
        up = 0 if parent is root else parent.clusters[0]
        entries.append(short_entry(b'..         ', ATTR_DIRECTORY, up, 0))
    for child in node.children:
        short = node.short_names[child]
        if not is_short_name(child.name):
            entries += long_name_entries(child.name, short)
        first = child.clusters[0] if child.clusters else 0
        entries.append(short_entry(short, child.attributes, first, child.size))
    data = b''.join(entries)
    put_data(fs, node.clusters, data)
    for child in node.children:
        if child.is_dir:
            write_directory(fs, child, node, None)
        else:
            with open(child.path, 'rb') as f:
                put_data(fs, child.clusters, f.read())


def put_data(fs, clusters, data):
    fs.chain(clusters)
    cb = fs.cluster_bytes()
    for i, c in enumerate(clusters):
        fs.data[c] = data[i * cb:(i + 1) * cb]


def boot_sector(fs, hidden, label):
    b = bytearray(fs.ss)
    b[0:3] = b'\xEB\x58\x90'
    b[3:11] = b'SIXTY64 '
    struct.pack_into('<HBHBHHBHHHII', b, 11, fs.ss, fs.spc, RESERVED_SECTORS, 2, 0, 0,
                     0xF8, 0, 32, 64, hidden, fs.total)
    struct.pack_into('<IHHIHH', b, 36, fs.fat_size, 0, 0, 2, 1, 6)
    b[64], b[66] = 0x80, 0x29
    struct.pack_into('<I', b, 67, 0xC6405000)
    b[71:82] = (label or 'NO NAME').upper().ljust(11)[:11].encode()
    b[82:90] = b'FAT32   '
    b[510:512] = b'\x55\xAA'
    return bytes(b)


def fsinfo_sector(fs, free_hint):
    b = bytearray(fs.ss)
    struct.pack_into('<I', b, 0, 0x41615252)
    free = sum(1 for v in fs.fat[2:] if v == 0) if free_hint else 0xFFFFFFFF
    struct.pack_into('<III', b, 484, 0x61417272, free, fs.next_free if free_hint else 0xFFFFFFFF)
    struct.pack_into('<I', b, 508, 0xAA550000)
    return bytes(b)


def write_filesystem(img, start, fs, label, free_hint):
    ss = fs.ss
    at = lambda sector: img.seek((start + sector) * ss)
    boot, info = boot_sector(fs, start, label), fsinfo_sector(fs, free_hint)
    for base in (0, 6):
        at(base)
        img.write(boot + info)
    fat = b''.join(struct.pack('<I', v) for v in fs.fat)
    for n in range(2):
        at(RESERVED_SECTORS + n * fs.fat_size)
        img.write(fat)
    data_start = RESERVED_SECTORS + 2 * fs.fat_size
    for c, data in fs.data.items():
        at(data_start + (c - 2) * fs.spc)
        img.write(data)


def write_gpt(img, sectors, ss, first, last):
    entry_sectors = GPT_ENTRIES * GPT_ENTRY_SIZE // ss
    mbr = bytearray(ss)
    struct.pack_into('<8BII', mbr, 446, 0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF, 1,
                     min(sectors - 1, 0xFFFFFFFF))
    mbr[510:512] = b'\x55\xAA'
    entries = bytearray(GPT_ENTRIES * GPT_ENTRY_SIZE)
    entries[0:16] = BASIC_DATA.bytes_le
    entries[16:32] = uuid.uuid4().bytes_le
    struct.pack_into('<QQQ', entries, 32, first, last, 0)
    name = 'SIXTYFOUR'.encode('utf-16-le')
    entries[56:56 + len(name)] = name

    def header(current, backup, table):
        h = bytearray(92)
        h[0:8] = b'EFI PART'
        struct.pack_into('<IIIIQQQQ', h, 8, 0x00010000, 92, 0, 0, current, backup,
                         2 + entry_sectors, sectors - 2 - entry_sectors)
        h[56:72] = uuid.uuid4().bytes_le
        struct.pack_into('<QIII', h, 72, table, GPT_ENTRIES, GPT_ENTRY_SIZE, zlib.crc32(entries))
        struct.pack_into('<I', h, 16, zlib.crc32(h))
        return bytes(h).ljust(ss, b'\0')

    img.seek(0)
    img.write(bytes(mbr) + header(1, sectors - 1, 2) + entries)
    img.seek((sectors - 1 - entry_sectors) * ss)
    img.write(entries + header(sectors - 1, 1, sectors - 1 - entry_sectors))


def write_mbr(img, sectors, ss, first, count):
    mbr = bytearray(ss)
    struct.pack_into('<8BII', mbr, 446, 0, 0, 2, 0, 0x0C, 0xFF, 0xFF, 0xFF, first, count)
    mbr[510:512] = b'\x55\xAA'
    img.seek(0)
    img.write(mbr)


def default_cluster(size):
    for limit, cluster in ((260 << 20, 512), (8 << 30, 4096), (16 << 30, 8192), (32 << 30, 16384)):
        if size <= limit:
            return cluster
    return 32768


def main():
    global root
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('out')
    ap.add_argument('--from', dest='sources', action='append', required=True,
                    help='folder to copy onto the disk; may be given more than once')
    ap.add_argument('--size', default='64M')
    ap.add_argument('--label', default='SIXTYFOUR')
    ap.add_argument('--table', choices=('gpt', 'mbr', 'none'), default='gpt')
    ap.add_argument('--sector', type=int, choices=(512, 4096), default=512)
    ap.add_argument('--cluster', type=int, help='cluster size in bytes')
    ap.add_argument('--fragment', action='store_true')
    ap.add_argument('--no-free-hint', action='store_true')
    args = ap.parse_args()

    size, ss = parse_size(args.size), args.sector
    sectors = size // ss
    if args.table == 'none':
        first, count = 0, sectors
    else:
        first = (1 << 20) // ss                             # 1 MiB aligned
        end = sectors - 1 - GPT_ENTRIES * GPT_ENTRY_SIZE // ss if args.table == 'gpt' else sectors
        count = end - first
    cluster = args.cluster or max(default_cluster(count * ss), ss)

    fs = Fat32(count, ss, cluster)
    root = read_tree(args.sources[0])
    for extra in args.sources[1:]:
        if os.path.isdir(extra):
            root.children += read_tree(extra).children
    names = [c.name.upper() for c in root.children]
    if len(names) != len(set(names)):
        sys.exit('the same name in more than one --from folder')
    root.clusters = []
    plan_directory(fs, root, args.label, args.fragment)
    write_directory(fs, root, None, args.label)

    with open(args.out, 'wb') as img:
        img.truncate(size)
        if args.table == 'gpt':
            write_gpt(img, sectors, ss, first, first + count - 1)
        elif args.table == 'mbr':
            write_mbr(img, sectors, ss, first, count)
        write_filesystem(img, first, fs, args.label, not args.no_free_hint)
    print('%s: %d MiB, %s, %d-byte sectors, %d-byte clusters, %d clusters'
          % (args.out, size >> 20, args.table.upper(), ss, cluster, fs.clusters))


root = None

if __name__ == '__main__':
    main()
