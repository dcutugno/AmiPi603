/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/* The way out of the tessellator when memory runs out: the compiler has it built in (the value is always 1).
   The jump is made by a function of its own: the built-in one must not be in the function that marks the place. */
#ifndef TESS_SETJMP_H
#define TESS_SETJMP_H
typedef void *jmp_buf[5];
#define setjmp(env) __builtin_setjmp(env)
void tess_leave(void **env) __attribute__((noreturn));
#define longjmp(env, value) tess_leave(env)
#endif
