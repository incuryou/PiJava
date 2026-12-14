#!/usr/bin/env python3
"""Compare the release NRO with the linked ELF, NACP and production resources.

This checks project build outputs, not the provenance of an arbitrary binary.
Never use assert here: the release gate must also run under python -O / -OO.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import tempfile

import build


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def aligned(n, boundary):
    return (n + boundary - 1) & -boundary


def verify_native(nro, elf):
    require(nro[16:24] == b'NRO0' + bytes(4) and len(nro) >= 128, 'bad NRO header')
    require(elf[:7] == b'\x7fELF\x02\x01\x01' and len(elf) >= 64 and
            struct.unpack_from('<HH', elf, 16) == (3, 183), 'not an AArch64 ELF64 PIE')
    require(not any(nro[28:32] + nro[60:64] + nro[96:128]), 'unexpected NRO header fields')
    phoff, = struct.unpack_from('<Q', elf, 32)
    stride, count = struct.unpack_from('<HH', elf, 54)
    require(stride == 56 and 64 <= phoff <= len(elf) - stride * count, 'bad ELF program headers')
    end = index = 0
    for i in range(count):
        typ, flags, pos, addr, _, size, mem, _ = struct.unpack_from(
            '<IIQQQQQQ', elf, phoff + i * stride)
        if typ != 1:  # PT_LOAD
            continue
        require(index < 3 and flags == (5, 4, 6)[index], 'unexpected ELF load permissions')
        start, length = struct.unpack_from('<II', nro, 32 + 8 * index)
        require(addr == start == end and 0 < aligned(size, 4096) == length and
                pos + size <= len(elf) and start + length <= len(nro) and size <= mem and
                (index == 2 or mem == size), 'ELF/NRO segment layout mismatch')
        # elf2nro writes its header into the first load segment at [16,128).
        skip = 0 if index else 128
        require(size >= skip and (index or elf[pos:pos + 16] == nro[:16]) and
                elf[pos + skip:pos + size] == nro[start + skip:start + size] and
                not any(nro[start + size:start + length]), 'ELF/NRO native segment mismatch')
        if index == 2:
            bss, = struct.unpack_from('<I', nro, 56)
            require(bss == aligned(mem, 4096) - length, 'NRO BSS mismatch')
        end += length
        index += 1
    require(index == 3 and end == struct.unpack_from('<I', nro, 24)[0], 'NRO image size mismatch')
    # Project switch.specs links a GNU SHA-1 build ID in the read-only segment.
    ro, length = struct.unpack_from('<II', nro, 40)
    note = struct.pack('<III', 4, 20, 3) + b'GNU\0' + nro[64:84]
    require(nro.find(note, ro, ro + length) >= 0 and not any(nro[84:96]), 'build ID mismatch')
    require(nro.find(build.VERSION.encode() + b'\0', ro, ro + length) >= 0, 'native version mismatch')
    return end


def verify_assets(nro, start, objects):
    require(nro[start:start + 8] == b'ASET' + bytes(4), 'NRO asset header mismatch')
    cursor = 56
    assets = []
    for i, path in enumerate((build.ROOT / 'assets/icon.jpg', objects / 'j2mevm.nacp', objects / 'romfs.bin')):
        off, size = struct.unpack_from('<QQ', nro, start + 8 + i * 16)
        require(off == cursor and size and start + off + size <= len(nro), 'bad asset bounds')
        data = nro[start + off:start + off + size]
        require(data == path.read_bytes(), 'embedded asset mismatch: ' + path.name)
        assets.append(data)
        cursor += size
    require(start + cursor == len(nro), 'unexpected bytes after NRO assets')
    version = build.NACP_VERSION.encode()
    require(len(assets[1]) == 0x4000 and 0 < len(version) < 16 and b'\0' not in version and
            assets[1][0x3060:0x3070] == version.ljust(16, b'\0'), 'NACP version mismatch')
    return assets[2]


def verify_index(data, table, size, base, width, records):
    """Check lookup chains used by the on-device filesystem, not just enumeration."""
    require(size and size % 4 == 0, 'bad RomFS index bounds')
    for bucket in range(size // 4):
        idx, = struct.unpack_from('<I', data, table + bucket * 4)
        while idx != 0xffffffff:
            require(idx in records, 'duplicate or invalid RomFS index link')
            records.remove(idx)
            pos = base + idx
            parent, = struct.unpack_from('<I', data, pos)
            idx, length = struct.unpack_from('<II', data, pos + width - 8)
            h = parent ^ 123456789
            for byte in data[pos + width:pos + width + length]:
                h = (((h >> 5) | (h << 27)) & 0xffffffff) ^ byte
            require(h % (size // 4) == bucket, 'incorrect RomFS hash bucket')
    require(not records, 'missing RomFS lookup entries')


def romfs_contents(data):
    """Walk the embedded tree, not just the staging directory beside romfs.bin."""
    header, dh, dhs, dt, ds, fh, fhs, ft, fs, blob = struct.unpack_from('<10Q', data)
    require(header == 80 and header <= blob <= dh and dh + dhs <= dt and dt + ds <= fh and
            fh + fhs <= ft and ft + fs == len(data), 'bad RomFS table bounds')
    sentinel = 0xffffffff
    pending = [(0, 0, '')]
    dirs, files, contents = set(), set(), {}
    dir_bytes = file_bytes = 0
    while pending:
        idx, parent, prefix = pending.pop()
        require(idx not in dirs and idx + 24 <= ds, 'bad RomFS directory link')
        dirs.add(idx)
        p, sibling, child, file_id, _, n = struct.unpack_from('<6I', data, dt + idx)
        require(p == parent and idx + 24 + n <= ds, 'bad RomFS directory entry')
        name = data[dt + idx + 24:dt + idx + 24 + n].decode('utf-8')
        require(bool(idx) == bool(name) and '/' not in name and name not in ('.', '..'),
                'bad RomFS directory name')
        dir_bytes += 24 + aligned(n, 4)
        if sibling != sentinel:
            require(idx != 0, 'unexpected RomFS root sibling')
            pending.append((sibling, parent, prefix))
        if name:
            prefix += name + '/'
        if child != sentinel:
            pending.append((child, idx, prefix))
        while file_id != sentinel:
            require(file_id not in files and file_id + 32 <= fs, 'bad RomFS file link')
            files.add(file_id)
            at = ft + file_id
            p, nxt, off, size, _, n = struct.unpack_from('<IIQQII', data, at)
            require(p == idx and file_id + 32 + n <= fs and blob + off + size <= dh,
                    'bad RomFS file entry')
            name = data[at + 32:at + 32 + n].decode('utf-8')
            require(name and '/' not in name and prefix + name not in contents, 'bad RomFS filename')
            contents[prefix + name] = sha(data[blob + off:blob + off + size])
            file_bytes += 32 + aligned(n, 4)
            file_id = nxt
    require(dir_bytes == ds and file_bytes == fs, 'unreachable RomFS entries')
    verify_index(data, dh, dhs, dt, 24, dirs)
    verify_index(data, fh, fhs, ft, 32, files)
    return contents


def verify_resources(staged, data):
    source = build.ROOT / 'romfs'
    expected = {p.relative_to(source).as_posix() for d in ('classes', 'font', 'skins', 'ui', 'shaders')
                for p in (source / d).rglob('*') if p.is_file()}
    allowed = {'ui/pro-controller.rgba', 'ui/history-font.otf', 'ui/startup-advice.txt',
               'shaders/filter.vert.dksh', 'shaders/filter.frag.dksh', 'shaders/m3g.vert.dksh',
               'shaders/m3g.frag.dksh', 'shaders/m3g_skin.comp.dksh'}
    require({'font/cjk16.bin', 'font/small12.bin'} <= expected, 'missing ordinary game font')
    embedded = romfs_contents(data)
    require({p.relative_to(staged).as_posix() for p in staged.rglob('*') if p.is_file()} ==
            expected == embedded.keys(), 'production RomFS file set mismatch')
    files = []
    for path in sorted(expected):
        require(not path.lower().endswith('.jar') and
                (path.startswith(('classes/', 'font/', 'skins/')) or path in allowed),
                'unexpected production asset: ' + path)
        contents = (staged / path).read_bytes()
        require(contents == (source / path).read_bytes() and sha(contents) == embedded[path],
                'RomFS asset mismatch: ' + path)
        files.append({'path': path, 'sha256': embedded[path], 'size': len(contents)})
    return files


def verify():
    objects = build.BUILD / 'switch'
    path = build.BUILD / ('J2me-vm-' + build.VERSION + '.nro')
    nro = path.read_bytes()
    elf = (objects / 'j2mevm.elf').read_bytes()
    start = verify_native(nro, elf)
    romfs = verify_assets(nro, start, objects)
    files = verify_resources(objects / 'romfs-release', romfs)
    # Mirror tools/prepare_api_sets.describe, using hashes from the actual image.
    # Even a matching image, blob, stage and source can belong to a different VM.
    classes = [(f['path'][len('classes/'):], f['sha256']) for f in files
               if f['path'].startswith('classes/') and f['path'].endswith('.class')]
    identity = hashlib.sha256()
    for name, digest in sorted(classes):
        identity.update(name.encode('utf-8') + b'\0' + bytes.fromhex(digest))
    api_id = identity.hexdigest()
    # Read-only data may also contain historical IDs for save compatibility.
    # Require this specific active declaration, not just a recognized digest.
    header = (build.ROOT / 'src/api_sets_generated.h').read_bytes().splitlines()
    active = [line for line in header if line.startswith(b'inline constexpr const char* active_id=')]
    require(active == [('inline constexpr const char* active_id="' + api_id + '";').encode('ascii')],
            'native Java API identity mismatch: active header')
    ro, length = struct.unpack_from('<II', nro, 40)
    require(classes and nro.find(api_id.encode('ascii') + b'\0', ro, ro + length) >= 0,
            'native Java API identity mismatch')
    sources = {p.relative_to(build.ROOT).as_posix(): sha(p.read_bytes())
               for p in sorted((build.ROOT / 'src').rglob('*')) if p.is_file()}
    return dict(version=build.VERSION, passed=True, nro_sha256=sha(nro), nro_size=len(nro),
                elf_sha256=sha(elf), elf_machine='AArch64', nacp_version=build.NACP_VERSION,
                romfs_embedded_equal=True, nacp_embedded_equal=True, native_segments_equal=True,
                build_id=nro[64:84].hex(), java_api_id=api_id,
                romfs_files=files, source_sha256=sources,
                scope='static build/artifact integrity only; no physical Switch execution')


def write_report(path, report):
    path.parent.mkdir(parents=True, exist_ok=True)
    output = tempfile.NamedTemporaryFile('w', dir=path.parent, delete=False, encoding='utf-8')
    tmp = Path(output.name)
    try:
        with output:
            json.dump(report, output, indent=2)
            output.write('\n')
        os.replace(tmp, path)
    finally:
        tmp.unlink(missing_ok=True)


def check_report_destination(out):
    # The live lock may be an empty file. Replacing it would detach our lock
    # from the file other builders open, even before verification starts.
    require(not out.is_symlink(), 'report output must not be a symlink')
    path = out.resolve()
    for base, reserved in (
        (build.BUILD, {'.build.lock', 'switch-toolchain.json', 'switch', 'desktop'}),
        (build.ROOT, {'src', 'java', 'romfs', 'assets', 'tools', 'shaders', 'third_party',
                      'source-manifest.json', '.git'})):
        base = base.resolve()
        if base in path.parents:
            require(path.relative_to(base).parts[0].casefold() not in reserved,
                    'report output conflicts with project inputs')
    if build.BUILD.resolve() in path.parents:
        require(path.suffix.casefold() == '.json', 'build reports must use a .json filename')
    if out.exists():
        require(out.is_file(), 'report output must be a regular file')
        if out.stat().st_size:
            prior = json.loads(out.read_bytes())
            require(isinstance(prior, dict) and isinstance(prior.get('passed'), bool)
                    and (isinstance(prior.get('nro_sha256'), str)
                         or prior == {'passed': False, 'scope': 'verification not completed'}),
                    'output is not a release verification report')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    primary = build.BUILD / 'release-verification.json'
    parser.add_argument('--out', type=Path, default=primary,
                        help='report path; also refresh an existing default release report')
    out = parser.parse_args().out
    try:
        with build.build_lock():
            check_report_destination(out)
            # Named verification is still a recheck of this build. Retire the
            # live default first and publish it last, under the same build lock.
            # Do not create a default for named-only workflows or scan archives.
            targets = [out]
            if out != primary and (primary.is_symlink() or primary.exists()):
                check_report_destination(primary)
                if primary.stat().st_size and primary.resolve() != out.resolve():
                    targets.append(primary)
            for path in reversed(targets):
                write_report(path, {'passed': False, 'scope': 'verification not completed'})
            result = verify()
            for path in targets:
                write_report(path, result)
    except (OSError, ValueError, struct.error, build.BuildError) as error:
        print('Release verification failed:', error, file=sys.stderr)
        return 1
    print('Verified NRO J2me-vm-' + build.VERSION + '.nro', 'ROMFS files',
          len(result['romfs_files']), 'bytes', result['nro_size'])
    return 0


if __name__ == '__main__':
    sys.exit(main())
