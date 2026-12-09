#!/usr/bin/env python3
"""
Convert an ESP-IDF ELF binary into an MCUboot-compatible binary for ESP32.

Produces a binary with:
  [esp_image_load_header_t 32B]
  [IRAM segment data]
  [DRAM segment data]
  [padding to 64KB alignment]
  [flash.rodata data]
  [padding to 64KB alignment]
  [flash.text data]

The DRAM segment is patched with the flash physical addresses of the rodata
and text segments so that mcuboot_startup.c can configure the ESP32 flash
cache MMU before handing off to call_start_cpu0.

Usage:
  python elf2mcuboot.py <input.elf> <output.bin> [--slot-offset 0x10000] [--hdr-size 0x20]
"""

import argparse
import struct
import sys
import os

# ELF constants
EI_NIDENT = 16
ET_EXEC = 2
EM_XTENSA = 94
PT_LOAD = 1

# ESP32 memory regions
IRAM_LOW  = 0x40080000
IRAM_HIGH = 0x400A0000
DRAM_LOW  = 0x3FFB0000
DRAM_HIGH = 0x3FFC0000
DROM_LOW  = 0x3F400000
DROM_HIGH = 0x3F800000
IROM_LOW  = 0x400D0000
IROM_HIGH = 0x40400000

# MCUboot ESP32 load header
ESP_LOAD_HEADER_MAGIC = 0xACE637D3
LOAD_HEADER_SIZE = 32  # 8 x uint32_t

# Metadata sentinel
META_MAGIC = 0xDEADBEEF
META_SIZE = 7 * 4  # 7 x uint32_t

# MMU page size
MMU_BLOCK_SIZE = 0x10000


def read_elf_header(data):
    e_ident = data[:EI_NIDENT]
    if e_ident[:4] != b'\x7fELF':
        raise ValueError("Not an ELF file")
    ei_class = e_ident[4]
    if ei_class != 1:
        raise ValueError("Not a 32-bit ELF")
    ei_data = e_ident[5]
    if ei_data != 1:
        raise ValueError("Not little-endian ELF")

    hdr = struct.unpack_from('<HHIIIIIHHHHHH', data, EI_NIDENT)
    e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags, \
        e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = hdr

    if e_type != ET_EXEC:
        raise ValueError(f"Not an executable ELF (type={e_type})")

    return {
        'entry': e_entry,
        'phoff': e_phoff,
        'phentsize': e_phentsize,
        'phnum': e_phnum,
        'shoff': e_shoff,
        'shentsize': e_shentsize,
        'shnum': e_shnum,
        'shstrndx': e_shstrndx,
    }


def read_program_headers(data, elf):
    phdrs = []
    for i in range(elf['phnum']):
        off = elf['phoff'] + i * elf['phentsize']
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = \
            struct.unpack_from('<IIIIIIII', data, off)
        phdrs.append({
            'type': p_type,
            'offset': p_offset,
            'vaddr': p_vaddr,
            'paddr': p_paddr,
            'filesz': p_filesz,
            'memsz': p_memsz,
            'flags': p_flags,
            'align': p_align,
        })
    return phdrs


def read_symbol_table(data, elf):
    shoff = elf['shoff']
    shentsize = elf['shentsize']
    shnum = elf['shnum']
    shstrndx = elf['shstrndx']

    shstrtab_off = shoff + shstrndx * shentsize
    sh = struct.unpack_from('<IIIIIIIIII', data, shstrtab_off)
    strtab_data = data[sh[4]:sh[4] + sh[5]]

    symtab_sh = None
    symstrtab_sh = None

    for i in range(shnum):
        off = shoff + i * shentsize
        sh = struct.unpack_from('<IIIIIIIIII', data, off)
        sh_name_off = sh[0]
        sh_type = sh[1]
        name_end = strtab_data.find(b'\x00', sh_name_off)
        name = strtab_data[sh_name_off:name_end].decode('ascii', errors='replace')
        if name == '.symtab':
            symtab_sh = sh
        elif name == '.strtab':
            symstrtab_sh = sh

    if symtab_sh is None or symstrtab_sh is None:
        return {}

    sym_strtab = data[symstrtab_sh[4]:symstrtab_sh[4] + symstrtab_sh[5]]
    sym_offset = symtab_sh[4]
    sym_size = symtab_sh[5]
    sym_entsize = symtab_sh[9]
    num_syms = sym_size // sym_entsize

    symbols = {}
    for i in range(num_syms):
        off = sym_offset + i * sym_entsize
        st_name, st_value, st_size, st_info, st_other, st_shndx = \
            struct.unpack_from('<IIIBBH', data, off)
        name_end = sym_strtab.find(b'\x00', st_name)
        name = sym_strtab[st_name:name_end].decode('ascii', errors='replace')
        if name:
            symbols[name] = {'value': st_value, 'size': st_size, 'shndx': st_shndx}

    return symbols


def classify_segment(vaddr):
    if IRAM_LOW <= vaddr < IRAM_HIGH:
        return 'iram'
    if DRAM_LOW <= vaddr < DRAM_HIGH:
        return 'dram'
    if DROM_LOW <= vaddr < DROM_HIGH:
        return 'drom'
    if IROM_LOW <= vaddr < IROM_HIGH:
        return 'irom'
    return None


def align_up(val, alignment):
    return (val + alignment - 1) & ~(alignment - 1)


def main():
    parser = argparse.ArgumentParser(description='Convert ESP-IDF ELF to MCUboot binary')
    parser.add_argument('elf', help='Input ELF file')
    parser.add_argument('output', help='Output binary file')
    parser.add_argument('--slot-offset', type=lambda x: int(x, 0), default=0x10000,
                        help='Flash offset of the MCUboot primary slot (default: 0x10000)')
    parser.add_argument('--hdr-size', type=lambda x: int(x, 0), default=0x20,
                        help='MCUboot image header size (default: 0x20)')
    args = parser.parse_args()

    with open(args.elf, 'rb') as f:
        elf_data = f.read()

    elf = read_elf_header(elf_data)
    phdrs = read_program_headers(elf_data, elf)
    symbols = read_symbol_table(elf_data, elf)

    segments = {'iram': None, 'dram': None, 'drom': None, 'irom': None}
    for ph in phdrs:
        if ph['type'] != PT_LOAD or ph['filesz'] == 0:
            continue
        kind = classify_segment(ph['vaddr'])
        if kind and kind in segments:
            segments[kind] = ph

    for name in ['iram', 'dram', 'drom', 'irom']:
        if segments[name] is None:
            raise ValueError(f"Could not find {name.upper()} segment in ELF")

    iram = segments['iram']
    dram = segments['dram']
    drom = segments['drom']
    irom = segments['irom']

    iram_data = bytearray(elf_data[iram['offset']:iram['offset'] + iram['filesz']])
    if len(iram_data) % 4:
        iram_data += b'\x00' * (4 - len(iram_data) % 4)
    dram_data = bytearray(elf_data[dram['offset']:dram['offset'] + dram['filesz']])
    if len(dram_data) % 4:
        dram_data += b'\x00' * (4 - len(dram_data) % 4)
    drom_data = elf_data[drom['offset']:drom['offset'] + drom['filesz']]
    irom_data = elf_data[irom['offset']:irom['offset'] + irom['filesz']]

    # Find mcuboot_entry_point symbol for the entry address
    entry_sym = symbols.get('mcuboot_entry_point')
    if entry_sym is None:
        raise ValueError("Symbol 'mcuboot_entry_point' not found in ELF. "
                         "Build with mcuboot_startup.c included.")
    entry_addr = entry_sym['value']
    print(f"Entry point: mcuboot_entry_point @ 0x{entry_addr:08X}")

    # Find mcuboot_flash_meta symbol to know where to patch DRAM
    meta_sym = symbols.get('mcuboot_flash_meta')
    if meta_sym is None:
        raise ValueError("Symbol 'mcuboot_flash_meta' not found in ELF. "
                         "Build with mcuboot_startup.c included.")
    meta_addr = meta_sym['value']
    meta_offset_in_dram = meta_addr - dram['vaddr']
    print(f"Flash metadata: mcuboot_flash_meta @ 0x{meta_addr:08X} "
          f"(DRAM offset 0x{meta_offset_in_dram:X})")

    # Verify sentinel magic in DRAM data
    existing_magic = struct.unpack_from('<I', dram_data, meta_offset_in_dram)[0]
    if existing_magic != META_MAGIC:
        raise ValueError(f"Sentinel magic mismatch at DRAM offset 0x{meta_offset_in_dram:X}: "
                         f"expected 0x{META_MAGIC:08X}, got 0x{existing_magic:08X}")

    # Build the output binary layout:
    # offset 0x00: esp_image_load_header_t (32 bytes)
    # offset 0x20: IRAM data
    # offset 0x20 + iram_len: DRAM data
    # pad to MMU_BLOCK_SIZE alignment
    # drom data
    # pad to MMU_BLOCK_SIZE alignment
    # irom data

    payload_offset = LOAD_HEADER_SIZE  # 32 bytes for load header
    iram_payload_offset = payload_offset
    dram_payload_offset = iram_payload_offset + len(iram_data)

    after_dram = dram_payload_offset + len(dram_data)

    # drom needs: (slot_offset + hdr_size + drom_payload_offset) % MMU_BLOCK_SIZE == drom_vaddr % MMU_BLOCK_SIZE
    drom_vaddr_page_offset = drom['vaddr'] & (MMU_BLOCK_SIZE - 1)
    base_flash = args.slot_offset + args.hdr_size
    drom_payload_offset = align_up(after_dram, MMU_BLOCK_SIZE)
    # adjust for page offset alignment
    candidate = drom_payload_offset + drom_vaddr_page_offset
    actual_page_offset = (base_flash + candidate) & (MMU_BLOCK_SIZE - 1)
    if actual_page_offset != drom_vaddr_page_offset:
        drom_payload_offset = align_up(after_dram + MMU_BLOCK_SIZE, MMU_BLOCK_SIZE)
        candidate = drom_payload_offset + drom_vaddr_page_offset

    # Recalculate: place drom data so flash addr has correct page offset
    drom_payload_offset = align_up(after_dram, MMU_BLOCK_SIZE)
    drom_flash_addr = base_flash + drom_payload_offset
    needed_page_offset = drom['vaddr'] & (MMU_BLOCK_SIZE - 1)
    current_page_offset = drom_flash_addr & (MMU_BLOCK_SIZE - 1)
    if current_page_offset <= needed_page_offset:
        drom_payload_offset += (needed_page_offset - current_page_offset)
    else:
        drom_payload_offset += (MMU_BLOCK_SIZE - current_page_offset + needed_page_offset)

    after_drom = drom_payload_offset + len(drom_data)

    # Same alignment for irom
    irom_payload_offset = align_up(after_drom, MMU_BLOCK_SIZE)
    irom_flash_addr = base_flash + irom_payload_offset
    needed_page_offset = irom['vaddr'] & (MMU_BLOCK_SIZE - 1)
    current_page_offset = irom_flash_addr & (MMU_BLOCK_SIZE - 1)
    if current_page_offset <= needed_page_offset:
        irom_payload_offset += (needed_page_offset - current_page_offset)
    else:
        irom_payload_offset += (MMU_BLOCK_SIZE - current_page_offset + needed_page_offset)

    total_size = irom_payload_offset + len(irom_data)

    # Compute actual flash addresses for the metadata
    drom_paddr = base_flash + drom_payload_offset
    irom_paddr = base_flash + irom_payload_offset

    # Verify alignment
    assert (drom_paddr & (MMU_BLOCK_SIZE - 1)) == (drom['vaddr'] & (MMU_BLOCK_SIZE - 1)), \
        f"DROM alignment error: flash 0x{drom_paddr:08X} vs vaddr 0x{drom['vaddr']:08X}"
    assert (irom_paddr & (MMU_BLOCK_SIZE - 1)) == (irom['vaddr'] & (MMU_BLOCK_SIZE - 1)), \
        f"IROM alignment error: flash 0x{irom_paddr:08X} vs vaddr 0x{irom['vaddr']:08X}"

    print(f"\nSegment layout (payload offsets):")
    print(f"  Load header:  0x{0:06X} ({LOAD_HEADER_SIZE} bytes)")
    print(f"  IRAM data:    0x{iram_payload_offset:06X} ({len(iram_data)} bytes, "
          f"vaddr 0x{iram['vaddr']:08X})")
    print(f"  DRAM data:    0x{dram_payload_offset:06X} ({len(dram_data)} bytes, "
          f"vaddr 0x{dram['vaddr']:08X})")
    print(f"  flash.rodata: 0x{drom_payload_offset:06X} ({len(drom_data)} bytes, "
          f"vaddr 0x{drom['vaddr']:08X}, flash 0x{drom_paddr:08X})")
    print(f"  flash.text:   0x{irom_payload_offset:06X} ({len(irom_data)} bytes, "
          f"vaddr 0x{irom['vaddr']:08X}, flash 0x{irom_paddr:08X})")
    print(f"  Total size:   {total_size} bytes ({total_size / 1024:.1f} KB)")

    # Patch the metadata in DRAM data
    meta_patch = struct.pack('<IIIIIII',
                             META_MAGIC,
                             drom_paddr,
                             drom['vaddr'],
                             len(drom_data),
                             irom_paddr,
                             irom['vaddr'],
                             len(irom_data))
    dram_data[meta_offset_in_dram:meta_offset_in_dram + META_SIZE] = meta_patch
    print(f"\nPatched mcuboot_flash_meta at DRAM offset 0x{meta_offset_in_dram:X}")

    # Build the esp_image_load_header_t
    # Flash offsets must be from slot start (include imgtool header size)
    load_header = struct.pack('<IIIIIIII',
                              ESP_LOAD_HEADER_MAGIC,
                              entry_addr,
                              iram['vaddr'],
                              args.hdr_size + iram_payload_offset,
                              len(iram_data),
                              dram['vaddr'],
                              args.hdr_size + dram_payload_offset,
                              dram['filesz'])

    # Assemble the output binary
    output = bytearray(total_size)
    output[0:LOAD_HEADER_SIZE] = load_header
    output[iram_payload_offset:iram_payload_offset + len(iram_data)] = iram_data
    output[dram_payload_offset:dram_payload_offset + len(dram_data)] = dram_data
    output[drom_payload_offset:drom_payload_offset + len(drom_data)] = drom_data
    output[irom_payload_offset:irom_payload_offset + len(irom_data)] = irom_data

    with open(args.output, 'wb') as f:
        f.write(output)

    print(f"\nWrote {args.output} ({len(output)} bytes)")
    print(f"Next: sign with imgtool --header-size {args.hdr_size} --slot-size <slot_size>")


if __name__ == '__main__':
    main()
