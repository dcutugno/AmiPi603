/* SPDX-License-Identifier: MPL-2.0 */
#include "model.h"
#include "usb_worker.h"
#include <assert.h>
#include <stdlib.h>
#include <time.h>
struct Shared { struct Model model;struct UsbWork work;struct UsbPlatform base;unsigned sd; };
static uint64_t now(void* c) { return ((struct Shared*)c)->model.now; }
static void sd(void* c) { struct Shared* s=c;s->sd++;s->model.now+=2000; }
static void yield(void* c) { struct Shared* s=c;usbWorkYield(&s->work,c,now,sd); }
static uint32_t rd(void* c,uint32_t a) { struct Shared* s=c;yield(c);return s->base.read(&s->model,a); }
static void wr(void* c,uint32_t a,uint32_t b) { struct Shared* s=c;yield(c);s->base.write(&s->model,a,b); }
static uint64_t dma(void* c,const void* p,size_t n) { struct Shared* s=c;return s->base.dma(&s->model,p,n); }
static void publish(void* c,void* p,size_t n) { struct Shared* s=c;yield(c);s->base.publish(&s->model,p,n); }
static void acquire(void* c,void* p,size_t n) { struct Shared* s=c;yield(c);s->base.acquire(&s->model,p,n); }
static void relax(void* c) { struct Shared* s=c;yield(c);s->base.relax(&s->model); }
int main(void) {
    struct Shared* s=calloc(1,sizeof(*s));struct UsbHost* host;
    assert(!posix_memalign((void**)&host,65536,sizeof(*host)));modelInit(&s->model,host);s->base=modelPlatform(&s->model);
    struct UsbPlatform p={s,rd,wr,dma,publish,acquire,now,relax,4096};
    assert(!usbHostInit(host,&p));struct UsbStorage storage;usbStorageInit(&storage,host);
    modelConnect(&s->model,0,1);assert(!usbStorageScan(&storage));assert(storage.lun[0][0].present);
    assert(s->sd>20 && s->work.max_gap<=200);
    printf("MEASURE shared_worker sd_services=%u max_virtual_gap_us=%u SD_service_us=2000 excluded_from_gap=1\n",s->sd,s->work.max_gap);
    clock_t start=clock();for(unsigned i=0;i<100000;i++) { s->model.now+=10;yield(s); }
    printf("MEASURE priority_checks count=100000 cpu_ms=%.3f host_only=1\n",(double)(clock()-start)*1000/CLOCKS_PER_SEC);
    assert(s->work.max_gap<=200);assert(!usbHostStop(host));modelDestroy(&s->model);free(host);free(s);
    puts("PASS real cooperative scheduler yields to SD during model enumeration and cache/MMIO callbacks; excludes SD time from gap");
}
