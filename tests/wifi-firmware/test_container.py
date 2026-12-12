# SPDX-License-Identifier: MPL-2.0
"""Exercise production C parser/loader with synthetic inputs; no radio or network."""
import ctypes
import hashlib
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
FORK = ROOT / ('firmware' if (ROOT / 'firmware/src/wifi').is_dir() else 'firmware')
sys.path.insert(0, str(ROOT / 'tools/mkcard'))
import wifi_container as w


class File(ctypes.Structure):
    _fields_ = [('data', ctypes.c_void_p), ('size', ctypes.c_uint32)]


class Files(ctypes.Structure):
    _fields_ = [('file', File * 3)]


class ContainerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='amipi-wifi-container-')
        cls.work = Path(cls.tmp.name)
        library = cls.work / 'parser.so'
        cls.source = FORK / 'src/wifi/firmware_container.c'
        subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-shared', '-fPIC', str(cls.source), '-o', str(library)], check=True)
        cls.lib = ctypes.CDLL(str(library))
        cls.lib.wifiFirmwareParse.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(Files)]
        cls.lib.wifiFirmwareSHA256.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
        cls.files = {name: bytes((i * 13 + n) % 256 for i in range(size)) for n, (name, size) in enumerate(zip(w.NAMES, (643, 267, 55)))}
        cls.rom = bytes((i % 251 for i in range(w.ROM_SIZE)))
        cls.image = w.append(cls.rom, cls.files)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def cparse(self, data, valid):
        buf = ctypes.create_string_buffer(data)
        out = Files()
        for item in out.file:
            item.data = 123; item.size = 123
        self.assertEqual(self.lib.wifiFirmwareParse(buf, len(data), ctypes.byref(out)), int(valid))
        if valid:
            for i, name in enumerate(w.NAMES):
                self.assertEqual(ctypes.string_at(out.file[i].data, out.file[i].size), self.files[name])
                offset = out.file[i].data - ctypes.addressof(buf)
                self.assertEqual(offset % 4096, 0)
        else:
            self.assertTrue(all(not f.data and not f.size for f in out.file))

    def test_hash_reference(self):
        for n in (0, 1, 3, 55, 56, 63, 64, 65, 119, 120, 128, 4096, 1000000):
            data = bytes((i % 251 for i in range(n)))
            digest = ctypes.create_string_buffer(32)
            self.lib.wifiFirmwareSHA256(data, n, digest)
            self.assertEqual(digest.raw, hashlib.sha256(data).digest())

    def test_good_and_rom_unchanged(self):
        self.assertEqual(self.image[:w.ROM_SIZE], self.rom)
        self.assertEqual(w.parse(self.image), self.files)
        self.cparse(self.image, True)
        with self.assertRaises(ValueError):
            w.append(self.rom[:-1], self.files)
        with self.assertRaises(ValueError):
            w.append(self.rom, {w.NAMES[0]: b'one'})

    def test_rejections(self):
        cases = [b'', self.rom, self.image[:w.ROM_SIZE + 15], self.image[:-1], self.image + b'\0']
        # Header magic/count/reserved; filename/length/hash; padding; actual data.
        for offset in (w.ROM_SIZE, w.ROM_SIZE+8, w.ROM_SIZE+12, w.ROM_SIZE+4096,
                       w.ROM_SIZE+4096+32, w.ROM_SIZE+4096+36, w.ROM_SIZE+4096+40,
                       w.ROM_SIZE+16, w.ROM_SIZE+8192):
            data = bytearray(self.image); data[offset] ^= 0x80; cases.append(bytes(data))
        cases += [self.image[:n] for n in range(w.ROM_SIZE, len(self.image), 503)]
        for data in cases:
            with self.assertRaises(ValueError): w.parse(data)
            self.cparse(data, False)

    def test_native_loader_and_lifetime_contract(self):
        source = (FORK / 'src/wifi/wifi.c').read_text()
        loader = source[source.index('BOOL LoadFirmware('):source.index('/* A DHCP discover')]
        fixture = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "firmware_container.h"
typedef uint32_t ULONG;
typedef void *APTR;
typedef int BOOL;
#define FALSE 0
#define TRUE 1
struct Chip { unsigned c_ChipID; APTR c_FirmwareBase,c_CLMBase,c_ConfigBase; ULONG c_FirmwareSize,c_CLMSize,c_ConfigSize; };
struct SDIO { int unused; };
struct WiFiBase { struct SDIO *w_SDIO; APTR w_SDIOBase,w_GPIOBase; ULONG w_SDIOClock; };
static unsigned hardware;
static void *wifi_alloc(ULONG n, int clear) { (void)clear; return calloc(1,n); }
static void kprintf(const char *format,...) { (void)format; }
static uint32_t rd32le(uintptr_t p) { (void)p; hardware++; return 0; }
static void wr32le(uintptr_t p,uint32_t v) { (void)p;(void)v;hardware++; }
static uint32_t mbox_property(uint32_t t,uint32_t a,uint32_t b) { (void)t;(void)a;(void)b; hardware++; return 0; }
static struct SDIO *sdio_init(struct WiFiBase *b) { (void)b; return NULL; }
static int chip_init(struct SDIO *s) { (void)s; return 0; }
'''
        main = r'''
int main(int argc,char **argv) {
    assert(argc==3);
    FILE *f=fopen(argv[1],"rb"); assert(f); fseek(f,0,SEEK_END); long n=ftell(f); rewind(f);
    uint8_t *p=malloc((size_t)n+1); assert(p); assert(fread(p,1,(size_t)n,f)==(size_t)n); fclose(f);
    int expected=atoi(argv[2]);
    assert(WiFiFirmwareSetInitramfs(p,(size_t)n)==expected);
    struct Chip chip={0}; chip.c_ChipID=0x4345;
    assert(LoadFirmware(&chip)==expected);
    if (expected) {
        assert((uint8_t*)chip.c_FirmwareBase>=p && (uint8_t*)chip.c_FirmwareBase+chip.c_FirmwareSize<=p+n);
        assert((uint8_t*)chip.c_CLMBase>=p && (uint8_t*)chip.c_CLMBase+chip.c_CLMSize<=p+n);
        free(chip.c_ConfigBase);
    } else { assert(!WiFiStart()); assert(!hardware); }
    /* Reset state before releasing the backing memory, then prove no stale view. */
    assert(!WiFiFirmwareSetInitramfs(NULL,0)); assert(!WiFiFirmwareGet()); free(p);
    return 0;
}
'''
        c = self.work / 'loader.c'; c.write_text(fixture + loader + main)
        binary = self.work / 'loader'
        subprocess.run(['cc', '-std=c11', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I'+str(self.source.parent), str(c), str(self.source), '-o', str(binary)], check=True)
        for data, expected in ((self.image, 1), (self.rom, 0), (self.image[:-1], 0)):
            path = self.work / 'input'; path.write_bytes(data)
            subprocess.run([str(binary), str(path), str(expected)], check=True)
        start = (FORK / 'src/aarch64/start.c').read_text()
        self.assertLess(start.index('retain_initramfs = WiFiFirmwareSetInitramfs'), start.index('        RCInit();'))
        self.assertIn('if (!retain_initramfs) tlsf_free(tlsf, initramfs_loc);', start)
        self.assertIn('tlsf_malloc_aligned(tlsf, initramfs_size, 4096)', start)
        self.assertIn('initramfs_size = WIFI_ROM_SIZE;', start)

    def test_big_endian_release_and_embedded_compile(self):
        blobdir = self.work / 'embedded'
        blobdir.mkdir()
        for name, data in self.files.items():
            (blobdir / name).write_bytes(data)
        for embedded in (False, True):
            for name in ('wifi.c', 'firmware_container.c'):
                command = ['clang', '--target=aarch64_be-none-elf', '-std=gnu23', '-ffreestanding',
                           '-fno-builtin', '-mgeneral-regs-only', '-D_REGLOCK_H', '-DPPC_BOARD=1',
                           '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                           '-Wno-pointer-to-int-cast', '-Wno-macro-redefined', '-Wno-constant-conversion']
                for directory in ('include', 'src/wifi', 'src/wifi/compat', 'src/wifi/upstream'):
                    command.append('-I' + str(FORK / directory))
                if embedded:
                    command.append('-DWIFI_FIRMWARE_DIR="' + str(blobdir) + '"')
                command += ['-c', str(self.source.parent / name), '-o', str(self.work / (name + str(embedded) + '.o'))]
                subprocess.run(command, check=True)

    def test_boot_integration_syntax(self):
        # Compile the actual boot source; generated build inputs are declarations only.
        (self.work / 'version.h').write_text('#define VERSION_STRING "AmiPi603 host compile"\n#define VERSION_MAJOR 0\n#define VERSION_MINOR 0\n#define VERSION_PATCH 0\n#define GIT_SHA "host-test"\n')
        for model in ('16', '32'):
            (self.work / ('firmware_ps' + model + '.bin.gz.h')).write_text('const unsigned char firmware_ps' + model + '_bin_gz[] = {0};\nconst unsigned int firmware_ps' + model + '_bin_gz_len = 1;\n')
        for board in (0, 1):
            command = ['clang', '--target=aarch64_be-none-elf', '-std=gnu23', '-ffreestanding',
                       '-fno-builtin', '-fsyntax-only', '-D_REGLOCK_H', '-DRASPI', '-DPISTORM',
                       '-DPISTORM_ANY_MODEL', '-DPPC_BOARD='+str(board), '-DENABLE_DISASM=0',
                       '-Werror', '-Wno-asm-operand-widths', '-I'+str(self.work)]
            for directory in ('include', 'external/libdeflate', 'src/pistorm'):
                command.append('-I'+str(FORK / directory))
            subprocess.run(command + [str(FORK / 'src/aarch64/start.c')], check=True)


if __name__ == '__main__': unittest.main()
