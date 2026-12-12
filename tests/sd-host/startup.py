#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Compile the unchanged core-dispatch block from production secondary_boot()."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
source = (root / "firmware/src/aarch64/start.c").read_text()
start = source.index("#ifdef PISTORM_ANY_MODEL", source.index("void secondary_boot(void)"))
end = source.index("\n    while(1)", start)
block = source[start:end]
out = Path(sys.argv[1])
for board in (0, 1):
    program = '''#include <assert.h>
#include <stdio.h>
#define PISTORM_ANY_MODEL
struct { int ppc_enable; } globals;
static int worker, unavailable, logger, housekeeper;
void SDWorker(void) { worker++; }
void SDWorkerReady(int enabled) { assert(!enabled); unavailable++; }
void serial_writer(void) { logger++; }
void ps_housekeeper(void) { housekeeper++; }
static void dispatch(int cpu_id, int async_log) {
''' + block + '''
}
int main(void) {
    for (int core = 0; core < 4; core++) for (int ppc = 0; ppc < 2; ppc++) for (int log = 0; log < 2; log++) {
        worker = unavailable = logger = housekeeper = 0; globals.ppc_enable = ppc;
        dispatch(core, log);
        assert(worker == (PPC_BOARD && core == 1 && ppc && !log));
        assert(unavailable == (PPC_BOARD && core == 1 && ppc && log));
        assert(logger == (core == 1 && log));
        assert(housekeeper == (core == 2));
    }
    puts("PASS: production startup core routing, async-log precedence and PPC_BOARD fallback");
}
'''
    (out / "startup.c").write_text(program)
    subprocess.run([sys.argv[2], "-std=gnu11", "-Wall", "-Wextra", "-Werror", f"-DPPC_BOARD={board}",
                    str(out / "startup.c"), "-o", str(out / "startup")], check=True)
    subprocess.run([str(out / "startup")], check=True)
