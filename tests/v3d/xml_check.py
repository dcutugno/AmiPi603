#!/usr/bin/env python3
"""Independent XML-field packer, MPL-2.0. Does not read the C encoder or its constants.

XML itself is the locally pinned Mesa input. PTEs are NOT in that XML: their
separate oracle below uses the documented hardware PFN/VALID/WRITEABLE facts.
"""
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#
# The clear-list ordering and GFXH-1742 workaround are adapted from Mesa
# src/gallium/drivers/v3d/v3dx_rcl.c and
# src/broadcom/vulkan/v3dvx_meta_common.c, revision
# 5719eb72fdfa70add61954c51e066b7d3642c729. Field layout: cle/v3d_packet.xml, v42.
#
# Copyright © 2017 Broadcom
# Copyright © 2021 Raspberry Pi Ltd
#
# Permission is hereby granted, free of charge, to any person obtaining a
# copy of this software and associated documentation files (the "Software"),
# to deal in the Software without restriction, including without limitation
# the rights to use, copy, modify, merge, publish, distribute, sublicense,
# and/or sell copies of the Software, and to permit persons to whom the
# Software is furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice (including the next
# paragraph) shall be included in all copies or substantial portions of the
# Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
# THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
# FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
# IN THE SOFTWARE.

import pathlib
import struct
import sys
import xml.etree.ElementTree as ET


def applicable(node):
    return int(node.get('min_ver', '0')) <= 42 <= int(node.get('max_ver', '999'))


def make_packer(xml_path):
    root = ET.parse(xml_path).getroot()
    enums = {e.attrib['name']: {v.attrib['name']: int(v.attrib['value'], 0)
                              for v in e.findall('value') if applicable(v)}
             for e in root.findall('enum') if applicable(e)}
    packets = {p.attrib['name']: p for p in list(root.findall('packet')) + list(root.findall('struct')) if applicable(p)}

    def pack(name, values=None):
        values = dict(values or {})
        packet = packets[name]
        prefix = 8 if packet.tag == 'packet' else 0
        result = int(packet.get('code', '0'))
        used = 255 if prefix else 0
        size = prefix
        for field in packet.findall('field'):
            if not applicable(field):
                continue
            width = int(field.attrib['size'])
            raw_start = field.attrib['start']
            start = prefix + (int(raw_start[:-1]) * 8 if raw_start.endswith('b') else int(raw_start))
            mask = ((1 << width) - 1) << start
            if name not in ('Texture Shader State', 'TMU Config Parameter 0', 'TMU Config Parameter 1'):
                assert not used & mask, (name, 'overlapping fields')
            used |= mask
            size = max(size, start + width)
            field_name = field.attrib['name']
            value = values.pop(field_name, int(field.get('default', '0'), 0))
            kind = field.attrib['type']
            if isinstance(value, str):
                choices = {v.attrib['name']: int(v.attrib['value'], 0) for v in field.findall('value')}
                value = choices[value] if value in choices else enums[kind][value]
            if kind in ('float', 'f187'):
                value = struct.unpack('<I', struct.pack('<f', value))[0]
            if kind == 'f187':
                value >>= 16
            if kind in ('u14.8', 'u4.8', 's8.8'):
                value = round(value * 256)
                if value < 0:
                    value += 1 << width
            if kind == 'address':
                low_bits = 32 - width
                assert value % (1 << low_bits) == 0
                value >>= low_bits
            if kind == 'int' and value < 0:
                value += 1 << width
            if field.get('minus_one') == 'true':
                value -= 1
            assert 0 <= value < 1 << width, (name, field_name, value)
            result |= value << start
        assert not values, (name, 'unknown fields', values)
        return result.to_bytes((size + 7) // 8, 'little')
    return pack


def lists(pack, tile_va, target_va, color, pool_va=0):
    common = pack('Tile Rendering Mode Cfg (Common)', {
        'Number of Render Targets': 1, 'Image Width (pixels)': 64, 'Image Height (pixels)': 64,
        'Early-Z disable': 1, 'Maximum BPP of all render targets': 'Render target maximum 32bpp'})
    clear = pack('Tile Rendering Mode Cfg (Clear Colors Part1)', {'Clear Color low 32 bits': color})
    mode = pack('Tile Rendering Mode Cfg (Color)', {'Render Target 0 Internal Type': '8'})
    zs = pack('Tile Rendering Mode Cfg (ZS Clear Values)', {'Z Clear Value': 1.0})
    block = pack('Tile List Initial Block Size', {'Use auto-chained tile lists': 1,
        'Size of first block in chained tile lists': 1 if pool_va else 0})
    supertile = pack('Multicore Rendering Supertile Cfg', {
        'Number of Bin Tile Lists': 1, 'Total Frame Height in Tiles': 1, 'Total Frame Width in Tiles': 1,
        'Total Frame Height in Supertiles': 1, 'Total Frame Width in Supertiles': 1,
        'Supertile Height in Tiles': 1, 'Supertile Width in Tiles': 1})
    coords = pack('Tile Coordinates')
    loads = pack('End of Loads')
    dummy = pack('Store Tile Buffer General', {'Buffer to Store': 'None'})
    clear_tile = pack('Clear Tile Buffers', {'Clear Z/Stencil Buffer': 1, 'Clear all Render Targets': 1})
    end = pack('End of Tile Marker')
    store = pack('Store Tile Buffer General', {'Address': target_va, 'Height in UB or Stride': 256,
                 'Output Image Format': 'rgba8', 'Decimate mode': 'sample 0', 'Memory Format': 'Raster'})
    branch = (pack('Prim List Format', {'primitive type': 'List Triangles'}) +
              pack('Branch to Implicit Tile List')) if pool_va else b''
    tile = pack('Tile Coordinates Implicit') + loads + branch + store + clear_tile + end + pack('Return from sub-list')
    base = pack('Multicore Rendering Tile List Set Base', {'address': pool_va}) if pool_va else b''
    rcl = common + clear + mode + zs + block + base + supertile
    rcl += coords + loads + dummy + clear_tile + end
    rcl += coords + loads + dummy + end + pack('Flush VCD cache')
    rcl += pack('Start Address of Generic Tile List', {'start': tile_va, 'end': tile_va + len(tile)})
    rcl += pack('Supertile Coordinates') + pack('End of rendering')
    return rcl, tile


def triangle(pack, draw_va):
    p = lambda name, **values: pack(name, values)
    bcl = pack('Number of Layers', {'Number of Layers': 1})
    bcl += pack('Tile Binning Mode Cfg', {'Height (in pixels)': 64, 'Width (in pixels)': 64,
        'Number of Render Targets': 1, 'tile allocation initial block size': 'tile allocation initial block size 128b'})
    bcl += p('Flush VCD cache') + p('Occlusion Query Counter') + p('Start Tile Binning')
    bcl += pack('clip_window', {'Clip Window Width in pixels': 64, 'Clip Window Height in pixels': 64})
    bcl += pack('Cfg Bits', {'Enable Forward Facing Primitive': 1, 'Enable Reverse Facing Primitive': 1,
                             'Depth-Test Function': 'ALWAYS'})
    bcl += pack('Point size', {'Point Size': 1.0}) + pack('Line width', {'Line width': 1.0})
    bcl += pack('Clipper XY Scaling', {'Viewport Half-Width in 1/256th of pixel': 8192.0,
                                     'Viewport Half-Height in 1/256th of pixel': -8192.0})
    bcl += pack('Clipper Z Scale and Offset', {'Viewport Z Scale (Zc to Zs)': .5, 'Viewport Z Offset (Zc to Zs)': .5})
    bcl += pack('Clipper Z min/max clipping planes', {'Minimum Zw': 0.0, 'Maximum Zw': 1.0})
    bcl += pack('Viewport Offset', {'Fine X': 32, 'Fine Y': 32})
    bcl += p('Color Write Masks') + p('Blend Enables')
    bcl += p('Zero All Flat Shade Flags') + p('Zero All Non-perspective Flags') + p('Zero All Centroid Flags')
    bcl += p('Transform Feedback Specs') + pack('Sample State', {'Coverage': 1.0, 'Mask': 15})
    bcl += pack('VCM Cache Size', {'Number of 16-vertex batches for rendering': 4,
                                  'Number of 16-vertex batches for binning': 4})
    bcl += pack('GL Shader State', {'address': draw_va + 0x1000, 'number of attribute arrays': 1})
    bcl += pack('Vertex Array Prims', {'mode': 'TRIANGLES', 'Length': 3, 'Index of First Vertex': 0})
    bcl += p('Flush')
    fields = {'Enable clipping': 1, 'Turn off early-z test': 1, 'Disable implicit point/line varyings': 1,
        'Coordinate Shader output VPM segment size': 1, 'Coordinate Shader input VPM segment size': 1,
        'Vertex Shader output VPM segment size': 1, 'Vertex Shader input VPM segment size': 1,
        'Min Coord Shader input segments required in play': 1, 'Min Vertex Shader input segments required in play': 1,
        'Address of default attribute values': draw_va + 0x3180}
    for name, code, uniforms, final in [('Coordinate', 0x2000, 0x3100, 1), ('Vertex', 0x2100, 0x3120, 1),
                                         ('Fragment', 0x2200, 0x3140, 0)]:
        fields[name+' Shader Code Address'] = draw_va + code
        fields[name+' Shader Uniforms Address'] = draw_va + uniforms
        fields[name+' Shader 4-way threadable'] = 1
        fields[name+' Shader start in final thread section'] = final
        fields[name+' Shader Propagate NaNs'] = 1
    record = pack('GL Shader State Record', fields)
    attr = pack('GL Shader State Attribute Record', {'Address': draw_va + 0x3000,
        'Vec size': 0, 'Type': 'Attribute float', 'Number of values read by Coordinate shader': 4,
        'Number of values read by Vertex shader': 4, 'Stride': 16, 'Maximum Index': 2})
    return bcl, record, attr


def check_triangle(pack):
    from qpu_asm import assemble, shaders
    for suffix, draw_va, tile_va, pool_va, target_va in [('', 0x30000, 0x11000, 0x100000, 0x21000),
        ('-alt', 0x12340000, 0x20000000, 0x30000000, 0x45670000)]:
        bcl, record, attr = triangle(pack, draw_va)
        rcl, tile = lists(pack, tile_va, target_va, 0xff563412, pool_va)
        compare('bcl'+suffix+'.bin', bcl)
        compare('record'+suffix+'.bin', record+attr)
        compare('triangle-rcl'+suffix+'.bin', rcl)
        compare('triangle-tile'+suffix+'.bin', tile)
        draw = bytearray(16384)
        draw[:len(bcl)] = bcl; draw[0x1000:0x1000+len(record+attr)] = record+attr
        for name, offset in [('cs',0x2000),('vs',0x2100),('fs',0x2200)]:
            code = b''.join(struct.pack('<Q', assemble(line)) for line in shaders()[name])
            draw[offset:offset+len(code)] = code
        draw[0x3000:0x3030] = struct.pack('<12f', -.75,.75,0,1, .75,.75,0,1, -.75,-.75,0,1)
        draw[0x3100:0x3108] = struct.pack('<2f',8192,-8192)
        draw[0x3120:0x3130] = struct.pack('<4f',8192,-8192,.5,.5)
        draw[0x3140:0x314c] = struct.pack('<ffI',1,0,0xffffffff)
        draw[0x3180:0x3190] = struct.pack('<4f',0,0,0,1)
        compare('draw'+suffix+'.bin', draw)
    print(f'PASS Mesa v42 XML oracle: BCL={len(bcl)}, shader record={len(record)}+{len(attr)}, triangle RCL={len(rcl)}/{len(tile)} bytes')
    print('PASS triangle draw buffer: LE64 QPU words, clip vertices, uniform order, two relocations')

def compare(name, expected):
    got = pathlib.Path(name).read_bytes()
    if got != expected:
        mismatch = next((i for i, pair in enumerate(zip(got, expected)) if pair[0] != pair[1]), min(len(got), len(expected)))
        raise AssertionError(f'{name}: byte {mismatch}, got={got.hex()} expected={expected.hex()}')


def main():
    pack = make_packer(sys.argv[1])
    for suffix, tile_va, target_va, color in [('', 0x11000, 0x21000, 0xff563412),
                                             ('-alt', 0x12340000, 0x56780000, 0x019abcde)]:
        rcl, tile = lists(pack, tile_va, target_va, color)
        compare('rcl' + suffix + '.bin', rcl)
        compare('tile' + suffix + '.bin', tile)
    print(f'PASS Mesa v42 XML oracle: RCL={len(rcl)} bytes, per-tile={len(tile)} bytes, two relocations/colors')
    check_triangle(pack)
    # Format facts from v3d_mmu.c / MMU registers; no GPL source imported or translated.
    compare('ptes.bin', struct.pack('<8I', 0, 0x10000000, 0x30012345, 0x10100000, 0x30ffffff, 0, 0, 0))
    print('PASS independent PTE byte oracle (4 KiB pages, 36-bit AXI)')


if __name__ == '__main__':
    main()
