#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Audit actual ARM64 .ko dependencies/CRCs and Nezha source load lists.

Requires pyelftools. This checks a build directory, not packaged images,
module signatures, firmware, or runtime probe. No missing module is waived by
default; --host-c-binder explicitly permits only the host Rust Binder exception.
"""
import argparse
import json
import struct
from pathlib import Path
from elftools.elf.elffile import ELFFile


def norm(name):
    return Path(name).name.removesuffix('.ko').replace('-', '_')


def imported_versions(elf, basic_required, extended_required):
    """Read both modpost formats. Long Rust symbols only fit in the extended table."""
    basic = elf.get_section_by_name('__versions')
    names = elf.get_section_by_name('__version_ext_names')
    crcs = elf.get_section_by_name('__version_ext_crcs')
    basic_versions = {}
    extended_versions = {}
    if basic_required and basic is None:
        raise ValueError('missing basic modversions')
    if basic is not None:
        raw = basic.data()
        if len(raw) % 64:
            raise ValueError('invalid basic modversion size')
        for crc, name in struct.iter_unpack('<Q56s', raw):
            symbol, sep, _ = name.partition(b'\0')
            if not sep or not symbol or symbol in basic_versions:
                raise ValueError('invalid or duplicate basic symbol')
            basic_versions[symbol] = crc
    if (names is None) != (crcs is None) or (extended_required and names is None):
        raise ValueError('missing extended modversion section')
    if names is not None:
        strings = names.data()
        values = crcs.data()
        if len(values) % 4:
            raise ValueError('invalid extended CRC size')
        start = 0
        for (crc,) in struct.iter_unpack('<I', values):
            end = strings.find(b'\0', start)
            symbol = strings[start:end]
            if end < start or not symbol or symbol in extended_versions:
                raise ValueError('invalid or duplicate extended symbol')
            extended_versions[symbol] = crc
            start = end + 1
        if any(strings[start:]):
            raise ValueError('extended names exceed CRC count')
        if basic is not None:
            # ARM64 modpost omits names of 56 bytes or more from the basic table.
            representable = {name: crc for name, crc in extended_versions.items() if len(name) < 56}
            if representable != basic_versions:
                raise ValueError('basic and extended modversions disagree')
    table = extended_versions if names is not None else basic_versions
    return {name.decode('ascii'): crc for name, crc in table.items()}, len(extended_versions)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--external', type=Path, action='append', default=[])
    ap.add_argument('--lists', type=Path, default=Path(__file__).resolve().parents[1] / 'android/nezha-native')
    ap.add_argument('--host-c-binder', action='store_true')
    ap.add_argument('--json', type=Path)
    args = ap.parse_args()
    errors, symbols, built, vermagics = [], {}, {}, set()
    roots = [args.out.resolve()] + [p.resolve() for p in args.external]
    paths = []
    config = roots[0] / '.config'
    options = set(config.read_text().splitlines()) if config.is_file() else set()
    btf_expected = 'CONFIG_DEBUG_INFO_BTF_MODULES=y' in options
    extended = 'CONFIG_EXTENDED_MODVERSIONS=y' in options
    basic = 'CONFIG_BASIC_MODVERSIONS=y' in options or not extended
    extended_checks = 0
    btf_modules = 0
    for root in roots:
        for line in (root / 'Module.symvers').read_text().splitlines():
            crc, name, *_ = line.split()
            value = int(crc, 16)
            if name in symbols and symbols[name] != value:
                errors.append('conflicting export CRC: ' + name)
            symbols[name] = value
        for line in (root / 'modules.order').read_text().splitlines():
            p = Path(line).with_suffix('.ko')
            # Kbuild can record M relative to the kernel output, absolute, or
            # relative to the individual module directory, depending on its caller.
            if not p.is_absolute():
                kernel_path = (roots[0] / p).resolve()
                p = kernel_path if kernel_path.is_relative_to(root) else root / p
            paths.append(p)
    builtins = {norm(x) for x in (args.out / 'modules.builtin').read_text().splitlines()}
    checks = 0
    for path in paths:
        if not path.is_file():
            errors.append('missing build output: ' + str(path))
            continue
        with path.open('rb') as f:
            elf = ELFFile(f)
            if elf['e_machine'] != 'EM_AARCH64' or elf.elfclass != 64 or not elf.little_endian:
                errors.append('not little-endian ARM64: ' + str(path))
            sec = elf.get_section_by_name('.modinfo')
            info = dict(x.decode().split('=', 1) for x in sec.data().split(b'\0') if b'=' in x) if sec else {}
            name = info.get('name', norm(path))
            if name in built:
                errors.append('duplicate module: ' + name)
            built[name] = {'file': path.name, 'depends': info.get('depends', '').split(',')}
            vermagics.add(info.get('vermagic', ''))
            btf = elf.get_section_by_name('.BTF')
            if btf is not None and btf['sh_size']:
                btf_modules += 1
            elif btf_expected:
                errors.append('missing configured module BTF: ' + str(path))
            try:
                versions, count = imported_versions(elf, basic, extended)
            except ValueError as error:
                errors.append(f'{path.name}: {error}')
                continue
            extended_checks += count
            checks += len(versions)
            for symbol, crc in versions.items():
                if symbols.get(symbol) != crc:
                    errors.append(f'{path.name}: CRC/export mismatch for {symbol}')
    if len(vermagics) != 1 or '' in vermagics:
        errors.append('mixed or absent vermagic: ' + repr(sorted(vermagics)))
    for name, info in built.items():
        for dep in filter(None, info['depends']):
            if norm(dep) not in built and norm(dep) not in builtins:
                errors.append(f'{name}: missing dependency {dep}')
    lists, exceptions = {}, []
    for path in sorted(args.lists.glob('modules.*')):
        requested = [line.split('#', 1)[0].strip() for line in path.read_text().splitlines()]
        requested = [name for name in requested if name]
        missing = []
        for name in requested:
            if norm(name) in built or norm(name) in builtins:
                continue
            if args.host_c_binder and name == 'rust_binder.ko':
                exceptions.append(path.name + ':rust_binder.ko')
            else:
                missing.append(name)
        lists[path.name] = {'entries': len(requested), 'missing': missing}
        errors.extend(path.name + ': missing ' + name for name in missing)
    result = {'scope': 'build outputs only; not image/signature/runtime validation',
              'modules': len(built), 'kernel_modules': len((args.out / 'modules.order').read_text().splitlines()),
              'external_directories': len(args.external), 'crc_checks': checks, 'modules_with_btf': btf_modules,
              'extended_crc_checks': extended_checks,
              'vermagic': sorted(vermagics), 'load_lists': lists,
              'explicit_host_exceptions': exceptions, 'errors': errors}
    if args.json:
        args.json.write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))
    raise SystemExit(bool(errors))


if __name__ == '__main__':
    main()
