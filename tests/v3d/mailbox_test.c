/* MPL-2.0. Test the same reservation used by the firmware and V3D clients. */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include "mailbox_lock.h"

unsigned rpi_mailbox_lock;
static unsigned count;

static void* worker(void* unused)
{
    (void)unused;
    for (unsigned i = 0; i < 20000; i++) {
        while (!rpiMailboxTryAcquire()) {}
        count++;
        rpiMailboxRelease();
    }
    return NULL;
}

int main(void)
{
    assert(rpiMailboxTryAcquire());
    // A poisoned or faulted owner cannot block the nonblocking experiment entry.
    for (unsigned i = 0; i < 1000; i++) {
        assert(!rpiMailboxTryAcquire());
    }
    rpiMailboxRelease();
    pthread_t threads[4];
    for (unsigned i = 0; i < 4; i++) {
        assert(!pthread_create(&threads[i], NULL, worker, NULL));
    }
    for (unsigned i = 0; i < 4; i++) {
        assert(!pthread_join(threads[i], NULL));
    }
    assert(count == 80000);
    puts("PASS mailbox reservation: busy owner refused, four concurrent clients serialized");
    return 0;
}
