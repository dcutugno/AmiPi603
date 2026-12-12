/* MPL-2.0. Two real host threads, production observer/event queue and shadow writes.
 * Include the worker to inspect payload order without adding firmware test APIs. */
#define main stageCMain
#include "stage_c_render.c"
#undef main
#include "paula_hdmi.c"
#include <pthread.h>
#include <sched.h>
#define COUNT 1000000u
static unsigned seed;
static void* producer_thread(void* unused)
{
    (void)unused;
    for (unsigned i=0;i<COUNT;i++) {
        while (__atomic_load_n(&head,__ATOMIC_RELAXED)-__atomic_load_n(&tail,__ATOMIC_ACQUIRE)==PAULA_EVENTS) { sched_yield(); }
        paulaHdmiObserve(0x100,seed+i,4);
    }
    return 0;
}
static void* consumer_thread(void* unused)
{
    (void)unused;
    for (unsigned i=0;i<COUNT;i++) {
        unsigned read=__atomic_load_n(&tail,__ATOMIC_RELAXED);
        while (read==__atomic_load_n(&head,__ATOMIC_ACQUIRE)) { sched_yield(); }
        const struct PaulaEvent* e=&events[read&(PAULA_EVENTS-1)];
        assert(e->value==seed+i && e->address==0x100 && e->bytes==4 && e->generation==generation && !e->tick);
        apply(e,0);
        assert(chip[0x100]==(uint8_t)((seed+i)>>24) && chip[0x103]==(uint8_t)(seed+i));
        __atomic_store_n(&tail,read+1,__ATOMIC_RELEASE);
    }
    return 0;
}
int main(void)
{
    assert(cycleDelta(0xfffffff0,0x10,0)==32 && cycleDelta(0xfffffff0,0x10,8)==2048);
    assert(cycleDelta(0x1fffffff0ULL,0x200000010ULL,64)==32);
    assert(cycleDelta(0x1fffffff0ULL,0x200000010ULL,72)==32);
    for (unsigned pass=0;pass<2;pass++) {
        seed=0x12340000+pass*COUNT;
        paulaInit(&model,chip,sizeof(chip),PAULA_PAL_HZ); paulaHdmiCapture(1);
        pthread_t producer_id,consumer_id;
        assert(!pthread_create(&producer_id,0,producer_thread,0));
        assert(!pthread_create(&consumer_id,0,consumer_thread,0));
        assert(!pthread_join(producer_id,0) && !pthread_join(consumer_id,0));
        assert(head==tail && !overflows && observed==COUNT && generation==pass+1);
        paulaHdmiCapture(0);
        assert(observer_calls==(uint64_t)(pass+1)*COUNT && observer_samples==observer_calls/256);
    }
    puts("PASS two-thread production SPSC: 2,000,000 ordered events, 60 ring wraps, generation reset, no torn payload/overflow; acquire/release");
    return 0;
}
