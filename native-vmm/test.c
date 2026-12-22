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
    nova_text_screen firmware;
    nova_console_boot_snapshot(&firmware);
    const char *brand="N O V A C L O U D";
    size_t brand_start=(11*NOVA_TEXT_COLS+(NOVA_TEXT_COLS-strlen(brand))/2)*2;
    for(size_t i=0;i<strlen(brand);i++)assert(firmware.cells[brand_start+2*i]==(uint8_t)brand[i]);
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
    const uint8_t io[]={0xb0,1,0xe6,0x81};load(v,io,sizeof(io));assert(nova_run(v,8)==NOVA_IO_FAULT&&v->output_len==0);
    const uint8_t delay_port[]={0xb0,1,0xe6,0x80,0xf4};
    load(v,delay_port,sizeof(delay_port));assert(nova_run(v,8)==NOVA_HALTED&&v->output_len==0);
    const uint8_t call[]={0xe8,1,0,0xf4,0xb8,0x34,0x12,0xc3};load(v,call,sizeof(call));assert(nova_run(v,10)==NOVA_HALTED&&v->regs[NOVA_AX]==0x1234&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS);
    // DS:BX+SI, SS:BP+disp8, direct absolute addresses, segment override.
    const uint8_t mem[]={0xb8,0x00,0x10,0x8e,0xd8,0xb8,0x00,0x20,0x8e,0xd0,
      0xbb,0x10,0x00,0xbe,0x02,0x00,0xbd,0x20,0x00,0xb8,0x34,0x12,0x89,0x00,
      0xc7,0x46,0xfe,0x78,0x56,0x8b,0x46,0xfe,0x3e,0x89,0x46,0xfe,
      0x8d,0x48,0xfe,0xa3,0x40,0x00,0x31,0xc0,0xa1,0x40,0x00,0xf4};
    load(v,mem,sizeof(mem));assert(nova_run(v,40)==NOVA_HALTED);
    assert(v->regs[NOVA_AX]==0x5678&&v->regs[NOVA_CX]==0x10);
    assert(nova_read8(v,0x1000,0x12)==0x34&&nova_read8(v,0x1000,0x13)==0x12);
    assert(nova_read8(v,0x2000,0x1e)==0x78&&nova_read8(v,0x1000,0x1e)==0x78);
    const uint8_t strings[]={0xbe,0x00,0x80,0xbf,0x10,0x80,0xb9,2,0,0xfc,0xac,0xaa,0xe2,0xfc,0xf4};
    load(v,strings,sizeof(strings));nova_write8(v,0,0x8000,'A');nova_write8(v,0,0x8001,'B');
    assert(nova_run(v,30)==NOVA_HALTED&&nova_read8(v,0,0x8010)=='A'&&nova_read8(v,0,0x8011)=='B');
    assert(v->regs[NOVA_SI]==0x8002&&v->regs[NOVA_DI]==0x8012);
    // REP MOVSB is resumable and cannot bypass the instruction budget.
    const uint8_t repmov[]={0xf3,0xa4,0xf4};
    load(v,repmov,sizeof(repmov));v->regs[NOVA_CX]=3;v->regs[NOVA_SI]=0x8000;v->regs[NOVA_DI]=0x8100;
    memcpy(v->ram+0x8000,"ABC",3);
    assert(nova_run(v,2)==NOVA_BUDGET&&v->regs[NOVA_CX]==1&&v->ip==NOVA_BOOT_ADDRESS);
    assert(memcmp(v->ram+0x8100,"AB",2)==0&&v->ram[0x8102]==0);
    assert(nova_run(v,2)==NOVA_HALTED&&memcmp(v->ram+0x8100,"ABC",3)==0);
    load(v,repmov,sizeof(repmov));assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_SI]==0);
    const uint8_t scan[]={0xf2,0xae,0xf4};
    load(v,scan,sizeof(scan));v->regs[NOVA_AX]='B';v->regs[NOVA_CX]=3;v->regs[NOVA_DI]=0x8000;
    memcpy(v->ram+0x8000,"ABC",3);
    assert(nova_run(v,4)==NOVA_HALTED&&v->regs[NOVA_CX]==1&&v->regs[NOVA_DI]==0x8002&&(v->flags&64));
    const uint8_t backwards[]={0xfd,0xf3,0xa5,0xf4};
    load(v,backwards,sizeof(backwards));v->regs[NOVA_CX]=2;v->regs[NOVA_SI]=0x8002;v->regs[NOVA_DI]=0x8102;
    memcpy(v->ram+0x8000,"ABCD",4);
    assert(nova_run(v,4)==NOVA_HALTED&&memcmp(v->ram+0x8100,"ABCD",4)==0);
    const uint8_t invalidrep[]={0xf3,0x90};
    load(v,invalidrep,sizeof(invalidrep));assert(nova_run(v,1)==NOVA_UNSUPPORTED);
    const uint8_t imm[]={0xb8,0,0,0x83,0xc0,0xff,0x81,0xe0,0xff,0x00,
      0x80,0xf0,0xff,0x83,0xf8,0,0xf4};
    load(v,imm,sizeof(imm));assert(nova_run(v,8)==NOVA_HALTED&&v->regs[NOVA_AX]==0&&(v->flags&64));
    const uint8_t memimm[]={0x81,0x06,0,0x80,0x34,0x12,0x83,0x3e,0,0x80,1,0xf4};
    load(v,memimm,sizeof(memimm));assert(nova_run(v,3)==NOVA_HALTED);
    assert(v->ram[0x8000]==0x34&&v->ram[0x8001]==0x12&&!(v->flags&64));
    const uint8_t testbits[]={0xb8,0,0x80,0xa9,0,0x80,0xf4};
    load(v,testbits,sizeof(testbits));assert(nova_run(v,3)==NOVA_HALTED&&v->regs[NOVA_AX]==0x8000&&(v->flags&128)&&!(v->flags&64));
    const uint8_t adcimm[]={0x83,0xd0,1};
    load(v,adcimm,sizeof(adcimm));assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==1);
    const uint8_t adc[]={0xf9,0xb8,0xff,0xff,0x15,0,0,0xf4};
    load(v,adc,sizeof(adc));assert(nova_run(v,5)==NOVA_HALTED&&v->regs[NOVA_AX]==0&&(v->flags&0x51)==0x51);
    const uint8_t sbb[]={0xf9,0xb0,0,0x1c,0xff,0xf4};
    load(v,sbb,sizeof(sbb));assert(nova_run(v,5)==NOVA_HALTED&&(v->regs[NOVA_AX]&255)==0&&(v->flags&0x51)==0x51);
    const uint8_t overflow[]={0xf9,0xb0,0x7f,0x80,0xd0,0,0xf4};
    load(v,overflow,sizeof(overflow));assert(nova_run(v,5)==NOVA_HALTED&&(v->regs[NOVA_AX]&255)==0x80&&(v->flags&0x881)==0x880);
    const uint8_t borrow[]={0xf9,0xb8,0,0x80,0xbb,0,0,0x19,0xd8,0xf4};
    load(v,borrow,sizeof(borrow));assert(nova_run(v,6)==NOVA_HALTED&&v->regs[NOVA_AX]==0x7fff&&(v->flags&0x881)==0x800);
    const uint8_t incdec[]={0xb8,0xff,0xff,0x05,1,0,0x40,0x48,0xf4};
    load(v,incdec,sizeof(incdec));assert(nova_run(v,10)==NOVA_HALTED&&v->regs[NOVA_AX]==0&&(v->flags&0x41)==0x41);
    const uint8_t badseg[]={0x8e,0xc8};load(v,badseg,sizeof(badseg));assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->seg[NOVA_CS]==0&&v->ip==NOVA_BOOT_ADDRESS);
    // Execute stage 1 from 7C00, read stage 2 via INT 13h, then jump to it.
    uint8_t image[1024]={0};
    const uint8_t stage1[]={0xb8,0x01,0x02,0xbb,0x00,0x80,0xb9,0x02,0x00,
      0xba,0x80,0x00,0xcd,0x13,0x72,0x05,0xea,0x00,0x80,0x00,0x00,0xf4};
    const uint8_t stage2[]={0xb4,0x0e,0xb0,'S',0xcd,0x10,0xb0,'2',0xcd,0x10,0xf4};
    memcpy(image,stage1,sizeof(stage1));image[510]=0x55;image[511]=0xaa;
    memcpy(image+512,stage2,sizeof(stage2));
    assert(!nova_load_disk_image(v,image,513));
    assert(nova_load_disk_image(v,image,sizeof(image))&&v->regs[NOVA_DX]==0x80);
    assert(nova_run(v,30)==NOVA_HALTED&&v->output_len==2&&memcmp(v->output,"S2",2)==0);
    assert(memcmp(image+512,stage2,sizeof(stage2))==0); // read-only image
    // Invalid LBA, DMA crossing, wrong drive, and no partial memory modification.
    assert(nova_load_disk_image(v,image,sizeof(image)));
    v->ram[NOVA_BOOT_ADDRESS]=0xcd;v->ram[NOVA_BOOT_ADDRESS+1]=0x13;
    v->regs[NOVA_AX]=0x0201;v->regs[NOVA_CX]=3;v->regs[NOVA_BX]=0x8000;
    v->ram[0x8000]=0x5a;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&v->regs[NOVA_AX]==0x0400&&v->ram[0x8000]==0x5a);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0201;v->regs[NOVA_CX]=2;v->regs[NOVA_BX]=0xff00;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1));
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0201;v->regs[NOVA_DX]=0x81;v->regs[NOVA_BX]=0x8000;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&v->ram[0x8000]==0x5a);
    // Writes are denied and the disk image is unchanged.
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0301;v->regs[NOVA_DX]=0x80;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&memcmp(image+512,stage2,sizeof(stage2))==0);
    // EDD detection and extended disk addressing packet.
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x4100;v->regs[NOVA_BX]=0x55aa;v->regs[NOVA_DX]=0x80;
    assert(nova_run(v,1)==NOVA_BUDGET&&!(v->flags&1)&&v->regs[NOVA_BX]==0xaa55&&v->regs[NOVA_CX]==5);
    const uint8_t dap[]={16,0,1,0,0,0x90,0,0,1,0,0,0,0,0,0,0};
    memcpy(v->ram+0x600,dap,sizeof(dap));
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x4200;v->regs[NOVA_SI]=0x600;
    assert(nova_run(v,1)==NOVA_BUDGET&&!(v->flags&1)&&memcmp(v->ram+0x9000,stage2,sizeof(stage2))==0);
    v->ram[0x60f]=0x80;v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x4200;v->ram[0x9000]=0x77;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&v->ram[0x9000]==0x77&&v->ram[0x602]==0);
    // Writable private image: CHS and EDD writes are bounded and visible to reads.
    uint8_t writable[1536]={0}, diskout[512];
    writable[0]=0xcd;writable[1]=0x13;writable[510]=0x55;writable[511]=0xaa;
    assert(nova_load_writable_disk_image(v,writable,sizeof(writable)));
    memset(v->ram+0x8000,0x5a,512);
    v->regs[NOVA_AX]=0x0301;v->regs[NOVA_CX]=2;v->regs[NOVA_BX]=0x8000;
    assert(nova_run(v,1)==NOVA_BUDGET&&!(v->flags&1));
    assert(nova_disk_sector_dirty(v,1)&&!nova_disk_sector_dirty(v,0)&&!nova_disk_sector_dirty(v,2));
    assert(nova_disk_read_sector(v,1,diskout)&&memcmp(diskout,v->ram+0x8000,512)==0);
    assert(!nova_disk_read_sector(v,3,diskout));
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0201;v->regs[NOVA_BX]=0x8400;
    assert(nova_run(v,1)==NOVA_BUDGET&&!(v->flags&1)&&memcmp(v->ram+0x8000,v->ram+0x8400,512)==0);
    memcpy(v->ram+0x600,dap,sizeof(dap));v->ram[0x608]=2;
    memset(v->ram+0x9000,0xa5,512);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x4301;v->regs[NOVA_SI]=0x600;
    assert(nova_run(v,1)==NOVA_BUDGET&&!(v->flags&1)&&nova_disk_sector_dirty(v,2));
    assert(nova_disk_read_sector(v,2,diskout)&&memcmp(diskout,v->ram+0x9000,512)==0);
    // A multi-sector write outside capacity changes no bytes or dirty bits.
    v->ram[0x602]=2;memset(v->ram+0x9000,0x33,1024);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x4300;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&v->ram[0x602]==0);
    assert(nova_disk_read_sector(v,2,diskout)&&diskout[0]==0xa5&&diskout[511]==0xa5);
    assert(!nova_disk_sector_dirty(v,3));
    assert(nova_load_disk_image(v,writable,sizeof(writable))&&!nova_disk_sector_dirty(v,1));
    v->regs[NOVA_AX]=0x0301;v->regs[NOVA_CX]=2;v->regs[NOVA_BX]=0x8000;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&v->regs[NOVA_AX]==0x0300&&writable[512]==0x5a);
    // Guest-installed interrupt vector and IRET restore flags, CS and stack.
    const uint8_t interrupt[]={0xfb,0xf9,0xcd,0x60,0xf4};
    load(v,interrupt,sizeof(interrupt));
    v->ram[0x180]=0x00;v->ram[0x181]=0x80;
    const uint8_t handler[]={0xb8,0x34,0x12,0xf8,0xcf};
    memcpy(v->ram+0x8000,handler,sizeof(handler));
    assert(nova_run(v,3)==NOVA_BUDGET&&v->ip==0x8000&&!(v->flags&512)&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS-6);
    assert(nova_run(v,4)==NOVA_HALTED&&v->regs[NOVA_AX]==0x1234&&(v->flags&513)==513&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS);
    const uint8_t unknown_irq[]={0xcd,0x21};
    load(v,unknown_irq,sizeof(unknown_irq));assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->ip==NOVA_BOOT_ADDRESS);
    nova_write8(v,0xffff,0x10,0x42);assert(nova_read8(v,0,0)==0x42);
    nova_vm *other=calloc(1,sizeof(*other));assert(other);nova_reset(other);assert(nova_read8(other,0,0)==0);
    // Far call/return preserves caller CS and stack, including argument cleanup.
    const uint8_t farcall[]={0x6a,0xff,0x9a,0,0,0,8,0xf4};
    load(v,farcall,sizeof(farcall));
    const uint8_t farbody[]={0xb8,0x34,0x12,0xca,2,0};
    memcpy(v->ram+0x8000,farbody,sizeof(farbody));
    assert(nova_run(v,8)==NOVA_HALTED&&v->regs[NOVA_AX]==0x1234);
    assert(v->seg[NOVA_CS]==0&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS);
    const uint8_t segstack[]={0x68,0x34,0x12,0x1f,0x1e,0x07,0xf4};
    load(v,segstack,sizeof(segstack));
    assert(nova_run(v,8)==NOVA_HALTED&&v->seg[NOVA_DS]==0x1234&&v->seg[NOVA_ES]==0x1234);
    assert(v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS);
    const uint8_t indirect[]={0xb8,0x08,0x7c,0xff,0xd0,0xf4,0x90,0x90,0xbb,0x34,0x12,0xc3};
    load(v,indirect,sizeof(indirect));
    assert(nova_run(v,10)==NOVA_HALTED&&v->regs[NOVA_BX]==0x1234&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS);
    const uint8_t farind[]={0xff,0x1e,0x00,0x80,0xf4};
    load(v,farind,sizeof(farind));
    v->ram[0x8000]=0x00;v->ram[0x8001]=0x01;v->ram[0x8002]=0x00;v->ram[0x8003]=0x09;
    v->ram[0x9100]=0xcb;
    assert(nova_run(v,5)==NOVA_HALTED&&v->seg[NOVA_CS]==0&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS);
    const uint8_t stackmem[]={0xff,0x36,0x00,0x80,0x8f,0x06,0x02,0x80,0xf4};
    load(v,stackmem,sizeof(stackmem));v->ram[0x8000]=0x78;v->ram[0x8001]=0x56;
    assert(nova_run(v,5)==NOVA_HALTED&&v->ram[0x8002]==0x78&&v->ram[0x8003]==0x56);
    const uint8_t invalidfar[]={0xff,0xd8};
    load(v,invalidfar,sizeof(invalidfar));assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS);
    const uint8_t muldiv[]={0xf6,0xe3,0xf6,0xf3,0xf4};
    load(v,muldiv,sizeof(muldiv));v->regs[NOVA_AX]=200;v->regs[NOVA_BX]=3;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==600&&(v->flags&0x801)==0x801);
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==200);
    const uint8_t divword[]={0xf7,0xf3,0xf4};
    load(v,divword,sizeof(divword));v->regs[NOVA_DX]=1;v->regs[NOVA_AX]=1;v->regs[NOVA_BX]=3;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==21845&&v->regs[NOVA_DX]==2);
    load(v,divword,sizeof(divword));v->regs[NOVA_AX]=123;
    v->ram[0]=0x00;v->ram[1]=0x80;v->ram[0x8000]=0xf4;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==123);
    assert(nova_read8(v,0,v->regs[NOVA_SP])==0x00&&nova_read8(v,0,(uint16_t)(v->regs[NOVA_SP]+1))==0x7c);
    load(v,divword,sizeof(divword));v->regs[NOVA_DX]=1;v->regs[NOVA_BX]=1;
    assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->regs[NOVA_DX]==1&&v->ip==NOVA_BOOT_ADDRESS);
    const uint8_t signedmul[]={0xf6,0xeb,0xf4};
    load(v,signedmul,sizeof(signedmul));v->regs[NOVA_AX]=0xfe;v->regs[NOVA_BX]=3;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0xfffa&&!(v->flags&0x801));
    load(v,signedmul,sizeof(signedmul));v->regs[NOVA_AX]=0x80;v->regs[NOVA_BX]=2;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0xff00&&(v->flags&0x801)==0x801);
    const uint8_t signeddiv[]={0xf7,0xfb,0xf4};
    load(v,signeddiv,sizeof(signeddiv));v->regs[NOVA_AX]=0xfff9;v->regs[NOVA_DX]=0xffff;v->regs[NOVA_BX]=3;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0xfffe&&v->regs[NOVA_DX]==0xffff);
    load(v,signeddiv,sizeof(signeddiv));v->regs[NOVA_DX]=0x8000;v->regs[NOVA_BX]=0xffff;
    assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->regs[NOVA_DX]==0x8000&&v->regs[NOVA_AX]==0);
    const uint8_t signedbyte[]={0xf6,0xfb,0xf4};
    load(v,signedbyte,sizeof(signedbyte));v->regs[NOVA_AX]=0xfff9;v->regs[NOVA_BX]=3;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0xfffe);
    const uint8_t shifts[]={0xd0,0xe0,0xf4};
    load(v,shifts,sizeof(shifts));v->regs[NOVA_AX]=0x4080;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0x4000&&(v->flags&0x841)==0x841);
    const uint8_t sar[]={0xc1,0xf8,4,0xf4};
    load(v,sar,sizeof(sar));v->regs[NOVA_AX]=0x8000;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0xf800);
    const uint8_t zero_shift[]={0xd3,0xe8,0xf4};
    load(v,zero_shift,sizeof(zero_shift));v->regs[NOVA_AX]=0x1234;v->regs[NOVA_CX]=32;v->flags=0x843;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0x1234&&v->flags==0x843);
    const uint8_t memshift[]={0xc0,0x2e,0x00,0x80,1,0xf4};
    load(v,memshift,sizeof(memshift));v->ram[0x8000]=0x81;
    assert(nova_run(v,2)==NOVA_HALTED&&v->ram[0x8000]==0x40&&(v->flags&0x801)==0x801);
    // A paused guest can resume on a host-supplied keyboard event, without host I/O.
    const uint8_t console[]={0xb4,1,0xcd,0x16,0xb4,0,0xcd,0x16,0xb4,0x0e,0xcd,0x10,0xf4};
    load(v,console,sizeof(console));
    assert(nova_run(v,3)==NOVA_BUDGET&&(v->flags&64));
    assert(nova_run(v,1)==NOVA_WAIT_INPUT&&v->ip==NOVA_BOOT_ADDRESS+6);
    assert(nova_console_key(v,0x1e41));
    assert(nova_run(v,5)==NOVA_HALTED&&v->output_len==1&&v->output[0]=='A');
    nova_text_screen screen;
    nova_console_snapshot(v,&screen);
    assert(screen.cells[0]=='A'&&screen.cells[1]==7&&screen.cursor_col==1&&screen.cursor_row==0);
    assert(other->key_count==0&&other->ram[NOVA_TEXT_ADDRESS]==' ');
    // Peek does not consume input. Full queues reject new events and reset clears them.
    const uint8_t peek[]={0xb4,1,0xcd,0x16,0xf4};
    load(v,peek,sizeof(peek));assert(!nova_console_key(v,0));
    for(unsigned i=0;i<NOVA_KEY_CAPACITY;i++)assert(nova_console_key(v,(uint16_t)(i+1)));
    assert(!nova_console_key(v,0x1e41));
    assert(nova_run(v,3)==NOVA_HALTED&&!(v->flags&64)&&v->regs[NOVA_AX]==1&&v->key_count==NOVA_KEY_CAPACITY);
    load(v,console,sizeof(console));assert(v->key_count==0);
    // Cursor positioning, scroll and direct guest video memory writes.
    const uint8_t video[]={0xb8,0x00,0x02,0xba,79,24,0xcd,0x10,
        0xb8,'Z',0x0e,0xcd,0x10,0xb8,0,3,0xcd,0x10,0xf4};
    load(v,video,sizeof(video));
    nova_write8(v,0xb800,0,'X');nova_write8(v,0xb800,1,0x1f);
    nova_console_snapshot(v,&screen);assert(screen.cells[0]=='X'&&screen.cells[1]==0x1f);
    assert(nova_run(v,9)==NOVA_HALTED);
    nova_console_snapshot(v,&screen);
    assert(screen.cells[0]==' '&&screen.cells[(23*NOVA_TEXT_COLS+79)*2]=='Z');
    assert(screen.cursor_row==24&&screen.cursor_col==0&&v->regs[NOVA_DX]==0x1800);
    // Rejected input and an exhausted output log do not alter the displayed text.
    const uint8_t blocked[]={0xb8,'Q',0x0e,0xcd,0x10,0xf4};
    load(v,blocked,sizeof(blocked));v->output_len=NOVA_OUTPUT_SIZE;
    assert(nova_run(v,2)==NOVA_OUTPUT_FULL&&v->ip==NOVA_BOOT_ADDRESS+3);
    nova_console_snapshot(v,&screen);assert(screen.cells[0]==' '&&screen.cursor_col==0);
    // Rotate operations preserve arithmetic flags other than CF and defined OF.
    const uint8_t rol[]={0xd0,0xc0,0xf4};
    load(v,rol,sizeof(rol));v->regs[NOVA_AX]=0x1281;v->flags=0x46;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0x1203&&v->flags==0x847);
    const uint8_t ror[]={0xd1,0xc8,0xf4};
    load(v,ror,sizeof(ror));v->regs[NOVA_AX]=1;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0x8000&&(v->flags&0x801)==0x801);
    const uint8_t rcl[]={0xd0,0xd0,0xf4};
    load(v,rcl,sizeof(rcl));v->regs[NOVA_AX]=0x80;v->flags=3;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==1&&(v->flags&0x801)==0x801);
    const uint8_t rcr[]={0xd0,0x1e,0,0x80,0xf4};
    load(v,rcr,sizeof(rcr));v->flags=3;v->ram[0x8000]=2;
    assert(nova_run(v,2)==NOVA_HALTED&&v->ram[0x8000]==0x81&&(v->flags&0x801)==0x800);
    const uint8_t fullrol[]={0xc0,0xc0,8,0xf4};
    load(v,fullrol,sizeof(fullrol));v->regs[NOVA_AX]=1;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==1&&(v->flags&1));
    const uint8_t fullrcl[]={0xc0,0xd0,9,0xf4};
    load(v,fullrcl,sizeof(fullrcl));v->regs[NOVA_AX]=0x81;v->flags=0x847;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0x81&&v->flags==0x847);
    const uint8_t zeroror[]={0xd2,0xc8,0xf4};
    load(v,zeroror,sizeof(zeroror));v->regs[NOVA_AX]=0x81;v->regs[NOVA_CX]=32;v->flags=0x846;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0x81&&v->flags==0x846);
    // Exchanges, sign extension and flag transfer preserve unrelated state.
    const uint8_t exchange[]={0x86,0xe0,0x93,0x87,0x06,0,0x80,0xf4};
    load(v,exchange,sizeof(exchange));v->regs[NOVA_AX]=0x1234;v->regs[NOVA_BX]=0x5678;
    v->ram[0x8000]=0xcd;v->ram[0x8001]=0xab;v->flags=0x843;
    assert(nova_run(v,4)==NOVA_HALTED&&v->regs[NOVA_AX]==0xabcd&&v->regs[NOVA_BX]==0x3412);
    assert(v->ram[0x8000]==0x78&&v->ram[0x8001]==0x56&&v->flags==0x843);
    const uint8_t extend[]={0x98,0x99,0xf4};
    load(v,extend,sizeof(extend));v->regs[NOVA_AX]=0x1280;v->flags=0x843;
    assert(nova_run(v,3)==NOVA_HALTED&&v->regs[NOVA_AX]==0xff80&&v->regs[NOVA_DX]==0xffff&&v->flags==0x843);
    load(v,extend,sizeof(extend));v->regs[NOVA_AX]=0xff7f;v->regs[NOVA_DX]=0xffff;
    assert(nova_run(v,3)==NOVA_HALTED&&v->regs[NOVA_AX]==0x7f&&v->regs[NOVA_DX]==0);
    const uint8_t transfer[]={0x9e,0xf5,0x9f,0xf4};
    load(v,transfer,sizeof(transfer));v->regs[NOVA_AX]=0xff12;v->flags=0x802;
    assert(nova_run(v,4)==NOVA_HALTED&&v->regs[NOVA_AX]==0xd612&&v->flags==0x8d6);
    // PUSHA saves original SP; POPA ignores the saved SP slot.
    const uint8_t allregs[]={0x60,0x61,0xf4};
    load(v,allregs,sizeof(allregs));
    for(unsigned i=0;i<8;i++)if(i!=NOVA_SP)v->regs[i]=(uint16_t)(0x100+i);
    v->flags=0x843;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS-16);
    assert(nova_read8(v,0,NOVA_BOOT_ADDRESS-10)==0&&nova_read8(v,0,NOVA_BOOT_ADDRESS-9)==0x7c);
    nova_write8(v,0,NOVA_BOOT_ADDRESS-10,0xff);
    for(unsigned i=0;i<8;i++)if(i!=NOVA_SP)v->regs[i]=0;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_SP]==NOVA_BOOT_ADDRESS&&v->flags==0x843);
    for(unsigned i=0;i<8;i++)if(i!=NOVA_SP)assert(v->regs[i]==0x100+i);
    const uint8_t leave[]={0xc9,0xf4};
    load(v,leave,sizeof(leave));v->regs[NOVA_BP]=0x8000;v->ram[0x8000]=0x34;v->ram[0x8001]=0x12;
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_BP]==0x1234&&v->regs[NOVA_SP]==0x8002);
    for(unsigned op=0xe0;op<=0xe3;op++){
        uint8_t branch[]={(uint8_t)op,2,0xb0,0x55,0xf4};
        for(unsigned z=0;z<2;z++)for(unsigned cx=0;cx<3;cx++){
            load(v,branch,sizeof(branch));v->regs[NOVA_CX]=(uint16_t)cx;v->flags=(uint16_t)(2+64*z);
            unsigned next=op==0xe3?cx:(cx-1u)&65535u;
            bool take=op==0xe3?cx==0:next!=0&&(op==0xe2||z==(op==0xe1));
            assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_CX]==next&&v->flags==2+64*z);
            assert(v->ip==NOVA_BOOT_ADDRESS+(take?4:2));
        }
    }
    // ENTER/LEAVE frame allocation and nested frame copying.
    const uint8_t enter[]={0xc8,8,0,0,0xc9,0xf4};
    load(v,enter,sizeof(enter));v->regs[NOVA_BP]=0x9000;v->flags=0x843;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_BP]==0x7bfe&&v->regs[NOVA_SP]==0x7bf6);
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_BP]==0x9000&&v->regs[NOVA_SP]==0x7c00&&v->flags==0x843);
    const uint8_t nested[]={0xc8,0,0,0x22,0xf4};
    load(v,nested,sizeof(nested));v->regs[NOVA_BP]=0x9000;
    v->ram[0x8ffe]=0x34;v->ram[0x8fff]=0x12;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_BP]==0x7bfe&&v->regs[NOVA_SP]==0x7bfa);
    assert(v->ram[0x7bfc]==0x34&&v->ram[0x7bfd]==0x12&&v->ram[0x7bfa]==0xfe&&v->ram[0x7bfb]==0x7b);
    const uint8_t farload[]={0xc4,0x06,0,0x80,0xc5,0x1e,0,0x80,0xf4};
    load(v,farload,sizeof(farload));v->ram[0x8000]=0x78;v->ram[0x8001]=0x56;v->ram[0x8002]=0x34;v->ram[0x8003]=0x12;
    assert(nova_run(v,3)==NOVA_HALTED&&v->regs[NOVA_AX]==0x5678&&v->regs[NOVA_BX]==0x5678&&v->seg[NOVA_ES]==0x1234&&v->seg[NOVA_DS]==0x1234);
    const uint8_t badfarload[]={0xc4,0xc0};
    load(v,badfarload,sizeof(badfarload));assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->ip==NOVA_BOOT_ADDRESS&&v->seg[NOVA_ES]==0);
    // Guest selects graphics mode, draws a pixel via BIOS and writes its virtual framebuffer.
    const uint8_t graphics[]={0xb8,0x13,0,0xcd,0x10,
        0xb8,0x0c,0x0c,0xb9,1,0,0xba,2,0,0xcd,0x10,
        0xb8,0,0xa0,0x8e,0xc0,0x26,0xc6,0x06,0,0,5,
        0xba,0xc8,3,0xb0,5,0xee,0x42,0xb0,63,0xee,0xb0,0,0xee,0xb0,32,0xee,0xf4};
    load(v,graphics,sizeof(graphics));
    assert(nova_run(v,40)==NOVA_HALTED&&v->video_mode==0x13);
    nova_graphics_screen gs;
    assert(nova_console_graphics_snapshot(v,&gs)&&gs.pixels[0]==5&&gs.pixels[641]==12);
    assert(gs.palette[15]==255&&gs.palette[16]==0&&gs.palette[17]==130);
    assert(!nova_console_graphics_snapshot(other,&gs));
    const uint8_t videoquery[]={0xcd,0x10,0xf4};
    load(v,videoquery,sizeof(videoquery));v->regs[NOVA_AX]=0x0013;
    assert(nova_run(v,1)==NOVA_BUDGET);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0c07;v->regs[NOVA_CX]=320;
    assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->ram[NOVA_GRAPHICS_ADDRESS+320]==0);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0f00;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0x2813);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0003;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->video_mode==3&&!nova_console_graphics_snapshot(v,&gs));
    // Mouse BIOS observes only this VM's host-supplied pointer state.
    const uint8_t mouse[]={0xcd,0x33,0xf4};
    load(v,mouse,sizeof(mouse));
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0xffff&&v->regs[NOVA_BX]==3);
    assert(nova_console_pointer(v,65535,65535,3)&&!nova_console_pointer(v,65536,0,0));
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=3;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_BX]==3&&v->regs[NOVA_CX]==639&&v->regs[NOVA_DX]==199);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=7;v->regs[NOVA_CX]=10;v->regs[NOVA_DX]=109;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->mouse_x==109);
    assert(nova_console_pointer(v,0,0,0)&&v->mouse_x==10&&v->mouse_y==0&&other->mouse_buttons==0);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=7;v->regs[NOVA_CX]=100;v->regs[NOVA_DX]=2;
    assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->mouse_min_x==10&&v->mouse_max_x==109);
    // Bootloader hardware discovery reflects only the virtual machine.
    const uint8_t discover[]={0xcd,0x11,0xcd,0x12,0xcd,0x15,0xf4};
    load(v,discover,sizeof(discover));
    assert(v->ram[0x410]==0x20&&v->ram[0x413]==0x80&&v->ram[0x414]==2);
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0x20);
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==640);
    v->regs[NOVA_AX]=0x8800;v->flags|=1;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0&&!(v->flags&1));
    uint8_t edd_image[1536]={0xcd,0x13,0xf4};
    edd_image[510]=0x55;edd_image[511]=0xaa;
    assert(nova_load_disk_image(v,edd_image,sizeof(edd_image))&&v->ram[0x475]==1);
    v->regs[NOVA_AX]=0x4800;v->regs[NOVA_SI]=0x8000;v->ram[0x8000]=30;v->ram[0x801a]=0xcc;
    assert(nova_run(v,1)==NOVA_BUDGET&&!(v->flags&1));
    assert(v->ram[0x8000]==26&&v->ram[0x8004]==1&&v->ram[0x8008]==16&&v->ram[0x800c]==63);
    assert(v->ram[0x8010]==3&&v->ram[0x8018]==0&&v->ram[0x8019]==2&&v->ram[0x801a]==0xcc);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x4800;v->regs[NOVA_SI]=0x8100;v->ram[0x8100]=25;v->ram[0x8102]=0xcc;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&v->ram[0x8100]==25&&v->ram[0x8102]==0xcc);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x4800;v->regs[NOVA_SI]=0xfff0;v->ram[0xfff0]=26;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&v->ram[0xfff0]==26);
    // A20 BIOS discovery must never claim an address capability absent from the VM.
    const uint8_t a20[]={0xcd,0x15,0xf4};
    load(v,a20,sizeof(a20));v->regs[NOVA_AX]=0x2402;v->flags|=1;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0&&!(v->flags&1));
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x2403;v->regs[NOVA_BX]=0xffff;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0&&v->regs[NOVA_BX]==0&&!(v->flags&1));
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x2400;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0&&!(v->flags&1));
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x2401;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&(v->regs[NOVA_AX]>>8)==0x86);
    // Byte INC/DEC preserve CF and update signed overflow.
    const uint8_t byteinc[]={0xfe,0xc0,0xfe,0xc8,0xf4};
    load(v,byteinc,sizeof(byteinc));v->regs[NOVA_AX]=0xab7f;v->flags=3;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0xab80&&(v->flags&0x801)==0x801);
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0xab7f&&(v->flags&0x801)==0x801);
    const uint8_t xlat[]={0x26,0xd7,0xf4};
    load(v,xlat,sizeof(xlat));v->seg[NOVA_ES]=0x1000;v->regs[NOVA_BX]=0xffff;v->regs[NOVA_AX]=0xab02;v->flags=0x843;
    nova_write8(v,0x1000,1,0x42);
    assert(nova_run(v,2)==NOVA_HALTED&&v->regs[NOVA_AX]==0xab42&&v->flags==0x843);
    const uint8_t imul[]={0x6b,0xc3,0xfe,0x69,0xcb,0,0x40,0xf4};
    load(v,imul,sizeof(imul));v->regs[NOVA_BX]=3;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0xfffa&&!(v->flags&0x801));
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_CX]==0xc000&&(v->flags&0x801)==0x801);
    const uint8_t badinc[]={0xfe,0xd0};
    load(v,badinc,sizeof(badinc));assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->ip==NOVA_BOOT_ADDRESS);
    // Explicit display page selection must not reset the cursor or screen.
    const uint8_t page_select[]={0xcd,0x10,0xf4};
    load(v,page_select,sizeof(page_select));v->regs[NOVA_AX]=0x0500;
    v->cursor_row=4;v->cursor_col=7;v->ram[NOVA_TEXT_ADDRESS]=0x41;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->cursor_row==4&&v->cursor_col==7&&v->ram[NOVA_TEXT_ADDRESS]==0x41);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0501;
    assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->ip==NOVA_BOOT_ADDRESS&&v->cursor_row==4&&v->cursor_col==7&&v->ram[NOVA_TEXT_ADDRESS]==0x41);
    // BIOS set/read cursor shape, visibility bit, BDA and VM isolation.
    const uint8_t cursor_shape[]={0xcd,0x10,0xf4};
    load(v,cursor_shape,sizeof(cursor_shape));load(other,cursor_shape,sizeof(cursor_shape));
    v->regs[NOVA_AX]=0x0100;v->regs[NOVA_CX]=0x200f;
    v->cursor_row=2;v->cursor_col=3;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->ram[0x461]==0x20&&v->ram[0x460]==0x0f);
    assert(other->ram[0x461]==6&&other->ram[0x460]==7);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0300;v->regs[NOVA_BX]=0;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_CX]==0x200f&&v->regs[NOVA_DX]==0x0203);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0100;v->regs[NOVA_CX]=0xc007;
    assert(nova_run(v,1)==NOVA_UNSUPPORTED&&v->ram[0x461]==0x20&&v->ram[0x460]==0x0f);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0003;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->ram[0x461]==6&&v->ram[0x460]==7);
    // Extended keyboard status reads guest modifiers without consuming a key.
    const uint8_t extended_shift[]={0xcd,0x16,0xf4};
    load(v,extended_shift,sizeof(extended_shift));load(other,extended_shift,sizeof(extended_shift));
    v->regs[NOVA_AX]=0x1200;v->ram[0x417]=0xa5;v->ram[0x418]=0xf7;v->ram[0x496]=0x0c;
    assert(nova_console_key(v,0x1e61));uint16_t old_flags=v->flags;
    assert(nova_run(v,1)==NOVA_BUDGET&&v->regs[NOVA_AX]==0xffa5&&v->key_count==1&&v->flags==old_flags);
    other->regs[NOVA_AX]=0x1200;
    assert(nova_run(other,1)==NOVA_BUDGET&&other->regs[NOVA_AX]==0&&other->key_count==0);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0200;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->regs[NOVA_AX]&255)==0xa5&&v->key_count==1);
    // Legacy CHS seek validates exact disk range without altering disk or guest buffer.
    uint8_t seek_image[1024]={0xcd,0x13,0xf4};
    seek_image[510]=0x55;seek_image[511]=0xaa;seek_image[512]=0x77;
    assert(nova_load_disk_image(v,seek_image,sizeof(seek_image)));
    v->regs[NOVA_AX]=0x0c00;v->regs[NOVA_CX]=2;v->regs[NOVA_DX]=0x80;
    v->ram[0x8000]=0xaa;
    assert(nova_run(v,1)==NOVA_BUDGET&&!(v->flags&1)&&v->ram[0x8000]==0xaa&&seek_image[512]==0x77);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0c00;v->regs[NOVA_CX]=3;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1)&&(v->regs[NOVA_AX]>>8)==4);
    v->ip=NOVA_BOOT_ADDRESS;v->regs[NOVA_AX]=0x0c00;v->regs[NOVA_CX]=0;
    assert(nova_run(v,1)==NOVA_BUDGET&&(v->flags&1));
    free(other);free(v);puts("PASS: boot sector, CPU arithmetic/flags, branching, stack, bounded execution, blocked I/O, memory wrap, VM isolation, ModR/M, segment overrides, string operations, two-stage disk boot, CHS/EDD reads and writes, dirty sectors, rejected disk ranges, BIOS teletype, virtual text/graphics screens, DAC palette, mouse state and resumable keyboard input.");
    return 0;
}




