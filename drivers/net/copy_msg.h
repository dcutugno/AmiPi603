/* SPDX-License-Identifier: MPL-2.0 */
#ifndef AMIGAPPC_WIFI_COPY_MSG_H
#define AMIGAPPC_WIFI_COPY_MSG_H
#include <exec/types.h>

/* SANA-II R5 copy hook message. Some SDK headers only declare Sana2Hook. */
struct wifi_copy_msg {
    ULONG method, size;
    APTR to, from;
    ULONG bytes;
};
#endif
