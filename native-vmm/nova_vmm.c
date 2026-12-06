// Original, restricted x86 real-mode interpreter. No QEMU/KVM or host I/O.
#include "nova_vmm.h"
#include <string.h>

enum { CF=1, PF=4, AF=16, ZF=64, SF=128, OF=2048 };
static size_t physical(uint16_t s, uint16_t o) { return (((size_t)s << 4) + o) & (NOVA_RAM_SIZE-1u); }
uint8_t nova_read8(const nova_vm *v,uint16_t s,uint16_t o) { return v->ram[physical(s,o)]; }
void nova_write8(nova_vm *v,uint16_t s,uint16_t o,uint8_t b) { v->ram[physical(s,o)]=b; }
void nova_reset(nova_vm *v) { memset(v,0,sizeof(*v)); v->flags=2; v->regs[NOVA_SP]=NOVA_BOOT_ADDRESS; }
bool nova_load_boot_sector(nova_vm *v,const uint8_t *b,size_t n) {
    if(!b || n!=512 || b[510]!=0x55 || b[511]!=0xaa) return false;
    nova_reset(v); memcpy(v->ram+NOVA_BOOT_ADDRESS,b,n); v->ip=NOVA_BOOT_ADDRESS; return true;
}
static uint8_t fetch8(nova_vm *v) { uint8_t b=nova_read8(v,v->seg[NOVA_CS],v->ip); v->ip=(uint16_t)(v->ip+1); return b; }
static uint16_t fetch16(nova_vm *v) { uint16_t lo=fetch8(v); return (uint16_t)(lo|((uint16_t)fetch8(v)<<8)); }
static uint8_t get8(const nova_vm *v,unsigned r) { return r<4?(uint8_t)v->regs[r]:(uint8_t)(v->regs[r-4]>>8); }
static void set8(nova_vm *v,unsigned r,uint8_t x) {
    unsigned i=r&3u; v->regs[i]=r<4?(uint16_t)((v->regs[i]&0xff00u)|x):(uint16_t)((v->regs[i]&0xffu)|((uint16_t)x<<8));
}
static void push(nova_vm *v,uint16_t x) {
    uint16_t sp=(uint16_t)(v->regs[NOVA_SP]-2);v->regs[NOVA_SP]=sp;
    nova_write8(v,v->seg[NOVA_SS],sp,(uint8_t)x);
    nova_write8(v,v->seg[NOVA_SS],(uint16_t)(sp+1),(uint8_t)(x>>8));
}
static uint16_t pop(nova_vm *v) {
    uint16_t sp=v->regs[NOVA_SP];uint16_t a=nova_read8(v,v->seg[NOVA_SS],sp);
    uint16_t b=nova_read8(v,v->seg[NOVA_SS],(uint16_t)(sp+1));
    v->regs[NOVA_SP]=(uint16_t)(sp+2);return (uint16_t)(a|(b<<8));
}
static uint16_t alu(nova_vm *v,uint16_t a,uint16_t b,unsigned bits,bool sub) {
    uint32_t mask=bits==8?0xffu:0xffffu, sign=(mask+1u)>>1;
    uint32_t wide=sub?(uint32_t)a-(uint32_t)b:(uint32_t)a+b;
    uint16_t r=(uint16_t)(wide&mask);
    v->flags=(uint16_t)(v->flags&~(CF|PF|AF|ZF|SF|OF));
    if(sub?a<b:wide>mask)v->flags|=CF;
    if(((a^b^r)&0x10u)!=0)v->flags|=AF;
    if(!r)v->flags|=ZF;
    if(r&sign)v->flags|=SF;
    if((sub?((a^b)&(a^r)):((~(a^b))&(a^r)))&sign)v->flags|=OF;
    unsigned parity=0;for(unsigned i=0;i<8;i++)parity^=(r>>i)&1u;
    if(!parity)v->flags|=PF;
    return r;
}
static enum nova_result output(nova_vm *v,uint16_t port,uint8_t b) {
    // Synthetic debug port only. Guest never accesses a host device.
    if(port!=0xe9)return NOVA_IO_FAULT;
    if(v->output_len>=NOVA_OUTPUT_SIZE)return NOVA_OUTPUT_FULL;
    v->output[v->output_len++]=b;return NOVA_BUDGET;
}
enum nova_result nova_run(nova_vm *v,uint64_t budget) {
    if(v->halted)return NOVA_HALTED;
    for(uint64_t n=0;n<budget;n++){
        uint16_t start=v->ip;
        uint8_t op=fetch8(v);v->instructions++;
        if(op>=0xb0&&op<=0xb7){set8(v,op-0xb0,fetch8(v));continue;}
        if(op>=0xb8&&op<=0xbf){v->regs[op-0xb8]=fetch16(v);continue;}
        if(op>=0x50&&op<=0x57){push(v,v->regs[op-0x50]);continue;}
        if(op>=0x58&&op<=0x5f){v->regs[op-0x58]=pop(v);continue;}
        switch(op){
        case 0x90: break;
        case 0xf4: v->halted=true;return NOVA_HALTED;
        case 0x04: set8(v,0,(uint8_t)alu(v,get8(v,0),fetch8(v),8,false));break;
        case 0x05: v->regs[NOVA_AX]=alu(v,v->regs[NOVA_AX],fetch16(v),16,false);break;
        case 0x2c: set8(v,0,(uint8_t)alu(v,get8(v,0),fetch8(v),8,true));break;
        case 0x2d: v->regs[NOVA_AX]=alu(v,v->regs[NOVA_AX],fetch16(v),16,true);break;
        case 0x3c: (void)alu(v,get8(v,0),fetch8(v),8,true);break;
        case 0x3d: (void)alu(v,v->regs[NOVA_AX],fetch16(v),16,true);break;
        case 0xeb: {int8_t d=(int8_t)fetch8(v);v->ip=(uint16_t)(v->ip+d);break;}
        case 0xe9: {int16_t d=(int16_t)fetch16(v);v->ip=(uint16_t)(v->ip+d);break;}
        case 0x74: case 0x75: {int8_t d=(int8_t)fetch8(v);if(((v->flags&ZF)!=0)==(op==0x74))v->ip=(uint16_t)(v->ip+d);break;}
        case 0xe8: {int16_t d=(int16_t)fetch16(v);push(v,v->ip);v->ip=(uint16_t)(v->ip+d);break;}
        case 0xc3: v->ip=pop(v);break;
        case 0xe6: case 0xee: {uint16_t port=op==0xe6?fetch8(v):v->regs[NOVA_DX];enum nova_result r=output(v,port,get8(v,0));if(r!=NOVA_BUDGET){v->ip=start;return r;}break;}
        default: v->fault_opcode=op;v->ip=start;return NOVA_UNSUPPORTED;
        }
    }
    return NOVA_BUDGET;
}
