#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
# SPDX-License-Identifier: GPL-2.0-or-later
#
# crvsets.py <MAME's hash/crvision.xml> > src/creativision/crvchips.inc: the CreatiVision cartridges
# MAME's software list has as more than one chip, by each chip's CRC (no names).
import sys
import xml.etree.ElementTree as ET

root = ET.parse(sys.argv[1]).getroot()
print('// Made by tools/crvsets.py from MAME\'s software list (hash/crvision.xml): the cartridges dumped as')
print('// more than one chip. Each chip: its CRC-32, where it goes, its size and the whole cartridge\'s size;')
print('// a cartridge\'s chips come together, its first with their count.')
print('const struct CrvChip crvChipList[] = {')
for software in root.findall('software'):
    for area in software.findall('part/dataarea'):
        size = int(area.get('size'), 0)
        roms = [rom for rom in area.findall('rom') if rom.get('crc')]
        if len(roms) < 2 and not (roms and int(roms[0].get('size'), 0) != size):
            continue
        for n, rom in enumerate(roms):
            print('\t{ 0x%s, 0x%04x, 0x%04x, 0x%04x, %d },' % (rom.get('crc').lower(), int(rom.get('offset', '0'), 0),
                int(rom.get('size'), 0), size, len(roms) if n == 0 else 0))
print('};')
