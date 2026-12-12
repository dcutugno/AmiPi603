/* SPDX-License-Identifier: MPL-2.0 */
/*
OS4 network-port register benchmark, without a C runtime.
Read the identifier at 0x00f70200 N times. Measure elapsed time externally
and subtract the N=0 baseline from the measured iteration count.
*/
#include <stdint.h>
#ifndef N
#define N 20000
#endif
int _start(void)
{
    volatile uint32_t *port = (volatile uint32_t *)0x00f70200;
    uint32_t sum = 0;
    for (int i = 0; i < N; i++) sum += port[0];
    return N && sum != (uint32_t)N * 0x41505746u ? 5 : 0;
}
