#include "nova_vmm.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void load(nova_vm *v,const uint8_t *code,size_t len){
    uint8_t b[512]={0};assert(len<=510);memcpy(b,code,len);b[510]=0x55;b[511]=0xaa;
    assert(nova_load_boot_sector(v,b,sizeof(b)));
}
int main(void){
    nova_vm *v=calloc(1,sizeof(*v));assert(v);
    uint8_t invalid[512]={0};assert(!nova_load_boot_sector(v,invalid,512));
    const uint8_t boot[]={0xb0,'N',0xe6,0xe9,0xb0,'V',0xe6,0xe9,0xf4};
    load(v,boot,sizeof(boot));assert(nova_run(v,20)==NOVA_HALTED);
    assert(v->output_len==2&&memcmp(v->output,"NV",2)==0);
    const uint8_t arithmetic[]={0xb8,0xff,0xff,0x05,1,0,0x74,2,0xb0,99,0xf4};
    load(v,arithmetic,sizeof(arithmetic));assert(nova_run(v,20)==NOVA_HALTED);
    assert(v->regs[NOVA_AX]==0&&(v->flags&0x41)==0x41);
    const uint8_t loop[]={0xeb,0xfe};load(v,loop,sizeof(loop));
    assert(nova_run(v,100)==NOVA_BUDGET&&v->instructions==100&&v->ip==NOVA_BOOT_ADDRESS);
    const uint8_t bad[]={0x0f,0x01};load(v,bad,sizeof(bad));assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->ip==NOVA_BOOT_ADDRESS);
    const uint8_t io[]={0xb0,1,0xe6,0x80};load(v,io,sizeof(io));assert(nova_run(v,8)==NOVA_IO_FAULT&&v->output_len==0);
    const uint8_t call[]={0xe8,1,0,0xf4,0xb8,0x34,0x12,0xc3};load(v,call,sizeof(call));assert(nova_run(v,10)==NOVA_HALTED&&v->regs[NOVA_AX]==0x1234&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS);
    nova_write8(v,0xffff,0x10,0x42);assert(nova_read8(v,0,0)==0x42);
    nova_vm *other=calloc(1,sizeof(*other));assert(other);nova_reset(other);assert(nova_read8(other,0,0)==0);
    free(other);free(v);puts("PASS: boot sector, CPU arithmetic/flags, branching, stack, bounded execution, blocked I/O, memory wrap and VM isolation.");
    return 0;
}
