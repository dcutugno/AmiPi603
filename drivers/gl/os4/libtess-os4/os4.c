/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/* What the tessellator of ../libtess needs beside its own files */

#include <stddef.h>
#include "setjmp.h"

__attribute__((noinline)) void tess_leave(void **env) { __builtin_longjmp(env, 1); }
int __gl_memInit(size_t most) { (void)most; return 1; }
