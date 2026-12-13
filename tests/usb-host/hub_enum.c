/* SPDX-License-Identifier: MPL-2.0 */
#include "model.h"
#include "usb_diag.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static struct Model model;
static struct UsbDiag diag;
static struct UsbHost* host;
static char logs[32768];static size_t used;
static void logLine(void* c,const char* s) { (void)c;size_t n=strlen(s);assert(n<sizeof(logs)-used);memcpy(logs+used,s,n+1);used+=n; }
static unsigned count(const char* needle) { unsigned n=0;const char* p=logs;while((p=strstr(p,needle))) {n++;p+=strlen(needle);}return n; }
static void fresh(void) {
    modelInit(&model,host);used=0;logs[0]=0;
    struct UsbPlatform io=modelPlatform(&model);usbDiagInit(&diag,host,0,logLine,0);assert(!usbDiagStart(&diag,&io));
    model.dev[0].is_hub=1;model.dev[0].hub_power_good=50;model.dev[0].hub_ttt=2;
    modelConnect(&model,0,1);
}
static void finish(void) {if(!host->failed)assert(!usbHostStop(host));modelDestroy(&model);}
int main(void) {
    assert(!posix_memalign((void**)&host,65536,sizeof(*host)));
    fresh();model.slow_power_clock=1;modelConnect(&model,2,1);
    assert(!usbDiagPoll(&diag));
    assert(host->device[0].hub_ports==4 && host->device[2].configured && diag.storage.lun[2][0].present);
    assert(model.hub_configures==1 && model.relax_calls>3200000 && !host->timeouts);
    assert(strstr(logs,"hub-ready ports=4 ttt=2 mtt=0 status=control-poll power_good_ms=100"));
    assert(strstr(logs,"LBA0 read-only OK") && !model.dev[2].writes && !model.dev[2].syncs);
    printf("MEASURE fast-clock hub_power_ms=100 relax_calls=%llu child_present=1 timeouts=0\n",(unsigned long long)model.relax_calls);
    puts("PASS real hub sequence: descriptor/configuration, slot Hub/TTT/ports, EP0-only polling, >2M-loop power wait, storage child INQUIRY/capacity/LBA0");finish();

    fresh();model.freeze_power_clock=1;
    assert(!usbDiagPoll(&diag));struct UsbPortState* ps=&host->port_state[0];
    assert(ps->state==USB_ENUM_BACKOFF && ps->attempts==1 && ps->step==USB_ENUM_POWER_GOOD);
    assert(ps->cc==0 && ps->command==0 && ps->detail==100 && host->timeouts==1 && !host->failed);
    assert(strstr(logs,"enum-fail step=power-good-wait detail=0x64 result=4 cc=0 cmd=0 attempt=1 state=backoff retry_ms=1000"));
    unsigned commands=host->commands,transfers=host->transfers,attachment=ps->attachment;
    for(unsigned i=0;i<100;i++) {modelPortChange(&model,0,1u<<21);assert(!usbDiagPoll(&diag));}
    assert(host->commands==commands && host->transfers==transfers && ps->attachment==attachment);
    assert(count(" insert ")==1 && !count(" remove") && count("enum-fail")==1);
    printf("MEASURE frozen-clock reason=%u step=%s cc=%u attempts=%u repeated_reset_events=100 extra_commands=0 extra_transfers=0\n",ps->reason,usbEnumStepName(ps->step),ps->cc,ps->attempts);
    puts("PASS power-wait stuck clock counted; reset-change events neither retry early nor invent remove/insert");finish();

    fresh();model.command_fail_type=12;model.command_fail_code=17;model.command_fail_hub=1;
    modelConnect(&model,1,1);assert(!usbDiagPoll(&diag));ps=&host->port_state[0];
    assert(!host->failed && host->device[1].configured && diag.storage.lun[1][0].present);
    assert(ps->state==USB_ENUM_BACKOFF && ps->step==USB_ENUM_HUB_CONTEXT && ps->cc==17 && ps->command==12);
    assert(!host->device[0].slot && host->device[0].port==1 && host->device[0].device_class==9);
    for(unsigned attempt=2;attempt<=3;attempt++) {
        commands=host->commands;model.now=ps->retry_at-1000;
        assert(!usbDiagPoll(&diag));assert(host->commands==commands && ps->attempts==attempt-1);
        model.now=ps->retry_at;assert(!usbDiagPoll(&diag));assert(ps->attempts==attempt);
    }
    assert(ps->state==USB_ENUM_FAILED && count("enum-fail")==3 && !count(" remove"));
    commands=host->commands;for(unsigned i=0;i<100;i++){model.now+=1000000;modelPortChange(&model,0,1u<<21);assert(!usbDiagPoll(&diag));}
    assert(host->commands==commands && ps->attempts==3 && ps->cc==17);
    uint32_t w[128];assert(usbDiagRead(&diag,1,w)==128 && w[112]==USB_ENUM_FAILED && w[113]==3 && w[116]==17 && w[117]==12 && !w[119] && w[126]==1);
    assert(strstr(logs,"enum-fail step=configure-hub-slot detail=0x0 result=3 cc=17 cmd=12 attempt=3 state=failed retry_ms=0"));
    modelConnect(&model,0,0);assert(!usbDiagPoll(&diag));assert(count(" remove")==1);
    model.command_fail_type=0;modelConnect(&model,0,1);assert(!usbDiagPoll(&diag));
    assert(ps->state==USB_ENUM_READY && ps->attempts==1 && host->device[0].hub_ports==4);
    puts("PASS rejected hub Configure Endpoint cc=17 survives Disable Slot; one-second retries, three-attempt stop, other port works, real replug resets budget");finish();

    const unsigned types[]={0,0xa0,0x23,0xa3};
    const unsigned requests[]={9,6,3,0};
    const unsigned steps[]={USB_ENUM_SET_CONFIG,USB_ENUM_HUB_DESCRIPTOR,USB_ENUM_PORT_POWER,USB_ENUM_PORT_STATUS};
    for(unsigned i=0;i<4;i++) {
        fresh();model.control_fail=1;model.control_fail_type=types[i];model.control_fail_request=requests[i];
        model.control_fail_index=i>=2?1:65535;model.control_fail_code=6;
        assert(!usbDiagPoll(&diag));ps=&host->port_state[0];
        assert(!host->failed && ps->step==steps[i] && ps->reason==USB_STALL && ps->cc==6 && ps->command==0);
        assert(ps->state==USB_ENUM_BACKOFF && ps->attempts==1 && count("enum-fail")==1);
        assert(!count(" remove"));finish();
    }
    puts("PASS exact control-failure steps and stall cc=6 retained across EP0 recovery, including hub status polling with backoff");

    fresh();model.dev[2].hub_reset_stuck=1;modelConnect(&model,2,1);assert(!usbDiagPoll(&diag));
    ps=&host->port_state[2];assert(ps->state==USB_ENUM_BACKOFF && ps->step==USB_ENUM_CHILD_RESET_WAIT && ps->cc==0);
    commands=host->commands;unsigned tries=ps->attempts;
    for(unsigned i=0;i<100;i++)assert(!usbDiagPoll(&diag));
    assert(ps->attempts==tries && host->commands==commands && count("enum-fail")==1 && !count(" remove"));
    puts("PASS child reset timeout is time-based, identifies hub port, backs off without false physical removal");finish();
    free(host);return 0;
}
