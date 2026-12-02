/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../src/capture.c"
void send_gateway(void) {}
void receive_gateway(void) {}
int main(int argc,char **argv) {
    assert(argc==2);
    assert(pkt_writer_open(&writer,argv[1],"ruRU")==0);
    atomic_store(&recording,1);
    unsigned char client[0x800]={0};
    uint32_t state=5;memcpy(client+0xb0,&state,4);
    uint32_t bytes[]={0x510001,0x12345678,0xabcdef01};
    struct {uint64_t vt, buffer;uint32_t capacity,size,position;} store={0,(uintptr_t)bytes,12,12,0};
    uint64_t regs[32]={0};regs[0]=(uintptr_t)client;regs[1]=(uintptr_t)&store;regs[2]=0;
    capture_registers(regs,0);
    regs[2]=99;store.position=4;capture_registers(regs,0);
    store.size=99;capture_registers(regs,0); /* Invalid datastore rejected. */
    uintptr_t connection=0x12345678;memcpy(client+0x1c0,&connection,8);
    regs[1]=connection;regs[3]=(uintptr_t)bytes;regs[4]=12;
    capture_registers(regs,1); /* Greeting flags clear, rejected. */
    uint32_t flags=1;memcpy(client+0x248+0x148,&flags,4);
    bytes[0]=0x4e000d;capture_registers(regs,1); /* Envelope rejected. */
    bytes[0]=0x4e000e;capture_registers(regs,1); /* Envelope rejected. */
    bytes[0]=0x4e0001;capture_registers(regs,1);
    regs[3]=1;capture_registers(regs,1); /* Invalid pointer safely rejected. */
    atomic_store(&recording,0);assert(pkt_writer_close(&writer)==0);
    free(packet_copy);
    return 0;
}
