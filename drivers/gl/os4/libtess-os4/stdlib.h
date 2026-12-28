/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/* Memory for the tessellator: the library has it (minigl.c) */
#ifndef TESS_STDLIB_H
#define TESS_STDLIB_H
#include <stddef.h>
void *malloc(size_t bytes);
void *realloc(void *memory, size_t bytes);
void free(void *memory);
#endif
