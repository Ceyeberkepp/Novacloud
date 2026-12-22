// Original, restricted x86 real-mode interpreter. No QEMU/KVM or host I/O.
#include "nova_vmm.h"
#include <string.h>

enum { CF=1, PF=4, AF=16, ZF=64, SF=128, IF=512, DF=1024, OF=2048 };
static size_t physical(uint16_t s, uint16_t o) { return (((size_t)s << 4) + o) & (NOVA_RAM_SIZE-1u); }
uint8_t nova_read8(const nova_vm *v,uint16_t s,uint16_t o) { return v->ram[physical(s,o)]; }
void nova_write8(nova_vm *v,uint16_t s,uint16_t o,uint8_t b) { v->ram[physical(s,o)]=b; }
// Keep the BIOS data area consistent with the single-page virtual display.
static void video_bda(nova_vm *v){
    unsigned cols=v->video_mode==0x13?40u:NOVA_TEXT_COLS;
    unsigned page_bytes=v->video_mode==0x13?0xfa00u:0x1000u;
    v->ram[0x449]=v->video_mode;
    v->ram[0x44a]=(uint8_t)cols;v->ram[0x44b]=(uint8_t)(cols>>8);
    v->ram[0x44c]=(uint8_t)page_bytes;v->ram[0x44d]=(uint8_t)(page_bytes>>8);
    v->ram[0x44e]=0;v->ram[0x44f]=0;
    v->ram[0x450]=v->cursor_col;v->ram[0x451]=v->cursor_row;
    v->ram[0x460]=v->cursor_end;v->ram[0x461]=v->cursor_start;
    v->ram[0x462]=0;
    v->ram[0x463]=0xd4;v->ram[0x464]=3;
    v->ram[0x484]=NOVA_TEXT_ROWS-1;
    v->ram[0x485]=v->video_mode==0x13?8:16;v->ram[0x486]=0;
}
static void text_clear(nova_vm *v) {
    for(size_t i=0;i<NOVA_TEXT_BYTES;i+=2){
        v->ram[NOVA_TEXT_ADDRESS+i]=' ';v->ram[NOVA_TEXT_ADDRESS+i+1]=7;
    }
    v->cursor_row=0;v->cursor_col=0;video_bda(v);
}
static void boot_line(nova_text_screen *screen,unsigned row,const char *line,uint8_t attr){
    size_t len=strlen(line);
    if(len>NOVA_TEXT_COLS||row>=NOVA_TEXT_ROWS)return;
    size_t start=(row*NOVA_TEXT_COLS+(NOVA_TEXT_COLS-len)/2u)*2u;
    for(size_t i=0;i<len;i++){screen->cells[start+i*2u]=(uint8_t)line[i];screen->cells[start+i*2u+1u]=attr;}
}
static void palette_reset(nova_vm *v){
    static const uint8_t base[16][3]={
        {0,0,0},{0,0,170},{0,170,0},{0,170,170},{170,0,0},{170,0,170},{170,85,0},{170,170,170},
        {85,85,85},{85,85,255},{85,255,85},{85,255,255},{255,85,85},{255,85,255},{255,255,85},{255,255,255}};
    memcpy(v->palette,base,sizeof(base));
    unsigned idx=16;
    for(unsigned r=0;r<6;r++)for(unsigned g=0;g<6;g++)for(unsigned b=0;b<6;b++,idx++){
        v->palette[idx*3]=(uint8_t)(r*51);v->palette[idx*3+1]=(uint8_t)(g*51);v->palette[idx*3+2]=(uint8_t)(b*51);
    }
    for(;idx<256;idx++){
        uint8_t gray=(uint8_t)((idx-232)*255/23);
        v->palette[idx*3]=gray;v->palette[idx*3+1]=gray;v->palette[idx*3+2]=gray;
    }
    v->dac_index=0;v->dac_component=0;v->dac_read_index=0;v->dac_read_component=0;v->dac_read_mode=false;
}
bool nova_console_graphics_snapshot(const nova_vm *v,nova_graphics_screen *screen){
    if(v->video_mode!=0x13||!screen)return false;
    memcpy(screen->pixels,v->ram+NOVA_GRAPHICS_ADDRESS,NOVA_GRAPHICS_BYTES);
    memcpy(screen->palette,v->palette,NOVA_PALETTE_BYTES);return true;
}
void nova_console_boot_snapshot(nova_text_screen *screen){
    memset(screen,0,sizeof(*screen));
    for(size_t i=0;i<NOVA_TEXT_BYTES;i+=2){screen->cells[i]=' ';screen->cells[i+1]=0x07;}
    boot_line(screen,6,"        /\\        ",0x0b);
    boot_line(screen,7,"       /  \\       ",0x0b);
    boot_line(screen,8,"    __/ /\\ \\__    ",0x0b);
    boot_line(screen,9,"   /___/  \\___\\   ",0x0b);
    boot_line(screen,11,"N O V A C L O U D",0x0f);
    boot_line(screen,13,"Original NovaCloud Virtual Firmware",0x07);
    boot_line(screen,16,"Starting virtual machine...",0x08);
}
void nova_console_snapshot(const nova_vm *v,nova_text_screen *screen){
    memcpy(screen->cells,v->ram+NOVA_TEXT_ADDRESS,NOVA_TEXT_BYTES);
    screen->cursor_row=v->cursor_row;screen->cursor_col=v->cursor_col;
}
bool nova_console_key(nova_vm *v,uint16_t key){
    if(!key || v->key_count>=NOVA_KEY_CAPACITY)return false;
    size_t tail=(v->key_head+v->key_count)%NOVA_KEY_CAPACITY;
    v->keys[tail]=key;v->key_count++;return true;
}
static void mouse_reset(nova_vm *v){
    v->mouse_min_x=0;v->mouse_max_x=639;v->mouse_min_y=0;v->mouse_max_y=199;
    v->mouse_x=320;v->mouse_y=100;v->mouse_buttons=0;
}
bool nova_console_pointer(nova_vm *v,unsigned x,unsigned y,unsigned buttons){
    if(x>65535u||y>65535u||buttons>7u)return false;
    v->mouse_x=(uint16_t)(v->mouse_min_x+(uint32_t)x*(v->mouse_max_x-v->mouse_min_x)/65535u);
    v->mouse_y=(uint16_t)(v->mouse_min_y+(uint32_t)y*(v->mouse_max_y-v->mouse_min_y)/65535u);
    v->mouse_buttons=(uint8_t)buttons;return true;
}
void nova_reset(nova_vm *v) {
    memset(v,0,sizeof(*v));v->flags=2;v->regs[NOVA_SP]=NOVA_BOOT_ADDRESS;v->video_mode=3;v->cursor_start=6;v->cursor_end=7;text_clear(v);palette_reset(v);mouse_reset(v);
    v->pic_mask=0xffu; // IRQ delivery is explicitly enabled by guest software.
    // BIOS data area mirrors the fixed, guest-visible machine configuration.
    v->ram[0x410]=0x20; // 80-column color display, no floppy or coprocessor
    v->ram[0x413]=0x80;v->ram[0x414]=0x02; // 640 KiB conventional RAM
}
bool nova_load_boot_sector(nova_vm *v,const uint8_t *b,size_t n) {
    if(!b || n!=512 || b[510]!=0x55 || b[511]!=0xaa) return false;
    nova_reset(v); memcpy(v->ram+NOVA_BOOT_ADDRESS,b,n); v->ip=NOVA_BOOT_ADDRESS; return true;
}
bool nova_load_disk_image(nova_vm *v,const uint8_t *image,size_t len) {
    if(!image || len<512 || len>NOVA_MAX_DISK_SIZE || len%512 ||
       !nova_load_boot_sector(v,image,512)) return false;
    v->disk=image;v->disk_len=len;v->regs[NOVA_DX]=0x80;v->ram[0x475]=1;return true;
}
bool nova_load_writable_disk_image(nova_vm *v,uint8_t *image,size_t len){
    if(!nova_load_disk_image(v,image,len))return false;
    v->disk_writable=image;return true;
}
bool nova_disk_sector_dirty(const nova_vm *v,size_t lba){
    return lba<v->disk_len/NOVA_DISK_SECTOR_SIZE &&
        (v->disk_dirty[lba/8u]&(1u<<(lba%8u)))!=0;
}
bool nova_disk_read_sector(const nova_vm *v,size_t lba,uint8_t out[NOVA_DISK_SECTOR_SIZE]){
    if(!out||!v->disk||lba>=v->disk_len/NOVA_DISK_SECTOR_SIZE)return false;
    memcpy(out,v->disk+lba*NOVA_DISK_SECTOR_SIZE,NOVA_DISK_SECTOR_SIZE);return true;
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
static uint16_t alu_carry(nova_vm *v,uint16_t a,uint16_t b,unsigned bits,bool sub,unsigned carry) {
    uint32_t mask=bits==8?0xffu:0xffffu, sign=(mask+1u)>>1;
    uint32_t rhs=(uint32_t)b+carry;
    uint32_t wide=sub?(uint32_t)a-rhs:(uint32_t)a+rhs;
    uint16_t r=(uint16_t)(wide&mask);
    v->flags=(uint16_t)(v->flags&~(CF|PF|AF|ZF|SF|OF));
    if(sub?(uint32_t)a<rhs:wide>mask)v->flags|=CF;
    if(((a^b^r)&0x10u)!=0)v->flags|=AF;
    if(!r)v->flags|=ZF;
    if(r&sign)v->flags|=SF;
    if((sub?((a^b)&(a^r)):((~(a^b))&(a^r)))&sign)v->flags|=OF;
    unsigned parity=0;for(unsigned i=0;i<8;i++)parity^=(r>>i)&1u;
    if(!parity)v->flags|=PF;
    return r;
}
static uint16_t alu(nova_vm *v,uint16_t a,uint16_t b,unsigned bits,bool sub){
    return alu_carry(v,a,b,bits,sub,0);
}
// 8086 ModR/M addressing: BP-based operands default to SS, others DS.
typedef struct { bool reg; unsigned index; uint16_t segment,offset; } operand;
static uint16_t read16(const nova_vm *v,uint16_t s,uint16_t o){
    uint16_t lo=nova_read8(v,s,o);return (uint16_t)(lo|((uint16_t)nova_read8(v,s,(uint16_t)(o+1))<<8));
}
static void write16(nova_vm *v,uint16_t s,uint16_t o,uint16_t x){
    nova_write8(v,s,o,(uint8_t)x);nova_write8(v,s,(uint16_t)(o+1),(uint8_t)(x>>8));
}
static operand decode_rm(nova_vm *v,uint8_t modrm,int override){
    unsigned mode=modrm>>6, rm=modrm&7u;
    operand out={.reg=mode==3,.index=rm};
    if(out.reg)return out;
    uint16_t base=0;unsigned segment=NOVA_DS;
    switch(rm){
    case 0:base=(uint16_t)(v->regs[NOVA_BX]+v->regs[NOVA_SI]);break;
    case 1:base=(uint16_t)(v->regs[NOVA_BX]+v->regs[NOVA_DI]);break;
    case 2:base=(uint16_t)(v->regs[NOVA_BP]+v->regs[NOVA_SI]);segment=NOVA_SS;break;
    case 3:base=(uint16_t)(v->regs[NOVA_BP]+v->regs[NOVA_DI]);segment=NOVA_SS;break;
    case 4:base=v->regs[NOVA_SI];break;
    case 5:base=v->regs[NOVA_DI];break;
    case 6:if(mode==0)base=fetch16(v);else {base=v->regs[NOVA_BP];segment=NOVA_SS;}break;
    case 7:base=v->regs[NOVA_BX];break;
    }
    if(mode==1)base=(uint16_t)(base+(int8_t)fetch8(v));
    if(mode==2)base=(uint16_t)(base+fetch16(v));
    out.segment=v->seg[override<0?segment:(unsigned)override];out.offset=base;return out;
}
static uint16_t read_operand(const nova_vm *v,operand o,bool word){
    if(o.reg)return word?v->regs[o.index]:get8(v,o.index);
    return word?read16(v,o.segment,o.offset):nova_read8(v,o.segment,o.offset);
}
static void write_operand(nova_vm *v,operand o,bool word,uint16_t x){
    if(o.reg){if(word)v->regs[o.index]=x;else set8(v,o.index,(uint8_t)x);}
    else if(word)write16(v,o.segment,o.offset,x);
    else nova_write8(v,o.segment,o.offset,(uint8_t)x);
}
static uint16_t logic_flags(nova_vm *v,uint16_t x,bool word){
    uint16_t r=(uint16_t)(x&(word?0xffffu:0xffu));
    v->flags=(uint16_t)(v->flags&~(CF|PF|AF|ZF|SF|OF));
    if(!r)v->flags|=ZF;
    if(r&(word?0x8000u:0x80u))v->flags|=SF;
    unsigned parity=0;for(unsigned i=0;i<8;i++)parity^=(r>>i)&1u;
    if(!parity)v->flags|=PF;
    return r;
}
static enum nova_result output(nova_vm *v,uint16_t port,uint8_t b) {
    // Virtual VGA DAC and debug port only. Guest never accesses a host device.
    // Firmware POST diagnostics and legacy I/O delay are guest-only no-ops.
    if(port==0x80)return NOVA_BUDGET;
    if(port==0x21){v->pic_mask=b;return NOVA_BUDGET;}
    if(port==0x20){
        // Single supported IRQ: OCW3 selects IRR/ISR; OCW2 acknowledges IRQ0.
        if(b==0x0a || b==0x0b){v->pic_read_isr=(b==0x0b);return NOVA_BUDGET;}
        if(b==0x20 || b==0x60){v->timer_in_service=false;return NOVA_BUDGET;}
        return NOVA_IO_FAULT;
    }
    if(port==0x3c7){v->dac_read_index=b;v->dac_read_component=0;v->dac_read_mode=true;return NOVA_BUDGET;}
    if(port==0x3c8){v->dac_index=b;v->dac_component=0;v->dac_read_mode=false;return NOVA_BUDGET;}
    if(port==0x3c9){
        uint8_t six=b&63u;
        v->palette[(unsigned)v->dac_index*3u+v->dac_component]=(uint8_t)((six<<2)|(six>>4));
        if(++v->dac_component==3){v->dac_component=0;v->dac_index++;}
        return NOVA_BUDGET;
    }
    if(port!=0xe9)return NOVA_IO_FAULT;
    if(v->output_len>=NOVA_OUTPUT_SIZE)return NOVA_OUTPUT_FULL;
    v->output[v->output_len++]=b;return NOVA_BUDGET;
}
// Original 80x25 text device; memory writes at B800:0000 are directly visible.
static void text_scroll(nova_vm *v){
    uint8_t *ram=v->ram+NOVA_TEXT_ADDRESS;
    const size_t line=NOVA_TEXT_COLS*2u;
    memmove(ram,ram+line,NOVA_TEXT_BYTES-line);
    for(size_t i=NOVA_TEXT_BYTES-line;i<NOVA_TEXT_BYTES;i+=2){
        ram[i]=' ';ram[i+1]=7;
    }
    v->cursor_row=NOVA_TEXT_ROWS-1;
}
static void text_teletype(nova_vm *v,uint8_t glyph){
    switch(glyph){
    case 7:break; // Bell has no host side effect.
    case 8:if(v->cursor_col)v->cursor_col--;break;
    case 10:v->cursor_row++;break;
    case 13:v->cursor_col=0;break;
    default:{
        size_t cell=((size_t)v->cursor_row*NOVA_TEXT_COLS+v->cursor_col)*2u;
        v->ram[NOVA_TEXT_ADDRESS+cell]=glyph;
        if(++v->cursor_col==NOVA_TEXT_COLS){v->cursor_col=0;v->cursor_row++;}
        break;
    }}
    if(v->cursor_row>=NOVA_TEXT_ROWS)text_scroll(v);
    video_bda(v);
}
static enum nova_result video_bios(nova_vm *v){
    uint8_t fn=get8(v,4);
    if(fn==0){
        uint8_t mode=get8(v,0)&0x7fu;
        if(mode!=3&&mode!=0x13)return NOVA_UNSUPPORTED;
        v->video_mode=mode;palette_reset(v);
        v->cursor_start=6;v->cursor_end=7;
        v->cursor_row=0;v->cursor_col=0;
        if(!(get8(v,0)&0x80u)){
            if(mode==3)text_clear(v);
            else memset(v->ram+NOVA_GRAPHICS_ADDRESS,0,NOVA_GRAPHICS_BYTES);
        }
        video_bda(v);
        return NOVA_BUDGET;
    }
    if((fn==0x0c||fn==0x0d)&&v->video_mode==0x13&&get8(v,7)==0){
        unsigned x=v->regs[NOVA_CX],y=v->regs[NOVA_DX];
        if(x>=NOVA_GRAPHICS_WIDTH||y>=NOVA_GRAPHICS_HEIGHT)return NOVA_UNSUPPORTED;
        size_t pos=NOVA_GRAPHICS_ADDRESS+y*NOVA_GRAPHICS_WIDTH+x;
        if(fn==0x0c)v->ram[pos]=get8(v,0);else set8(v,0,v->ram[pos]);
        return NOVA_BUDGET;
    }
    // Guest BIOS cursor shape (page zero). Bit 5 disables the text cursor.
    // Keep raw modeled scan-line values; no host console/UI mutation.
    if(fn==1&&v->video_mode==3){
        uint8_t start=get8(v,5),end=get8(v,1);
        if((start&0xc0u)||(end&0xe0u))return NOVA_UNSUPPORTED;
        v->cursor_start=start;v->cursor_end=end;video_bda(v);return NOVA_BUDGET;
    }
    // Only page zero is backed by the native display device.
    // Accept an explicit selection of that page, reject all others.
    if(fn==5){
        if(get8(v,0)!=0)return NOVA_UNSUPPORTED;
        return NOVA_BUDGET;
    }
    if(fn==2 && get8(v,7)==0){
        unsigned row=get8(v,6),col=get8(v,2);
        if(row>=NOVA_TEXT_ROWS||col>=NOVA_TEXT_COLS)return NOVA_UNSUPPORTED;
        v->cursor_row=(uint8_t)row;v->cursor_col=(uint8_t)col;video_bda(v);return NOVA_BUDGET;
    }
    if(fn==3 && get8(v,7)==0){
        v->regs[NOVA_CX]=(uint16_t)(((uint16_t)v->cursor_start<<8)|v->cursor_end);
        v->regs[NOVA_DX]=(uint16_t)((v->cursor_row<<8)|v->cursor_col);return NOVA_BUDGET;
    }
    // Scroll or clear a rectangular text window without moving the cursor.
    if((fn==6||fn==7)&&v->video_mode==3){
        unsigned top=get8(v,5),left=get8(v,1);
        unsigned bottom=get8(v,6),right=get8(v,2);
        if(top>bottom||left>right||bottom>=NOVA_TEXT_ROWS||right>=NOVA_TEXT_COLS)
            return NOVA_UNSUPPORTED;
        unsigned height=bottom-top+1u, lines=get8(v,0);
        if(!lines||lines>height)lines=height;
        size_t width=(right-left+1u)*2u;
        for(unsigned i=0;i<height;i++){
            unsigned row=fn==6?top+i:bottom-i;
            size_t dst=NOVA_TEXT_ADDRESS+((size_t)row*NOVA_TEXT_COLS+left)*2u;
            if(i<height-lines){
                unsigned srcrow=fn==6?row+lines:row-lines;
                size_t src=NOVA_TEXT_ADDRESS+((size_t)srcrow*NOVA_TEXT_COLS+left)*2u;
                memmove(v->ram+dst,v->ram+src,width);
            }else{
                for(size_t j=0;j<width;j+=2u){
                    v->ram[dst+j]=0x20;
                    v->ram[dst+j+1u]=get8(v,7);
                }
            }
        }
        return NOVA_BUDGET;
    }
    // BIOS character/attribute read and repeated writes on the active text page.
    if((fn==8||fn==9||fn==0x0a)&&v->video_mode==3&&get8(v,7)==0){
        size_t cell=(size_t)v->cursor_row*NOVA_TEXT_COLS+v->cursor_col;
        const size_t total=NOVA_TEXT_ROWS*NOVA_TEXT_COLS;
        if(cell>=total)return NOVA_UNSUPPORTED;
        if(fn==8){
            v->regs[NOVA_AX]=(uint16_t)(v->ram[NOVA_TEXT_ADDRESS+cell*2u]|
                ((uint16_t)v->ram[NOVA_TEXT_ADDRESS+cell*2u+1u]<<8));
        }else{
            size_t count=v->regs[NOVA_CX];
            if(count>total-cell)count=total-cell;
            for(size_t i=0;i<count;i++){
                size_t pos=NOVA_TEXT_ADDRESS+(cell+i)*2u;
                v->ram[pos]=get8(v,0);
                if(fn==9)v->ram[pos+1u]=get8(v,3);
            }
        }
        return NOVA_BUDGET;
    }
    // BIOS write string: ES:BP source, optional per-character attributes.
    if(fn==0x13&&v->video_mode==3&&get8(v,7)==0){
        unsigned mode=get8(v,0),row=get8(v,6),col=get8(v,2);
        if(mode>3||row>=NOVA_TEXT_ROWS||col>=NOVA_TEXT_COLS)return NOVA_UNSUPPORTED;
        unsigned stride=(mode&2u)?2u:1u;
        size_t count=v->regs[NOVA_CX],off=v->regs[NOVA_BP];
        size_t cell=(size_t)row*NOVA_TEXT_COLS+col;
        size_t total=NOVA_TEXT_ROWS*NOVA_TEXT_COLS;
        if(count>total-cell||count*stride>65536u-off)return NOVA_UNSUPPORTED;
        // Stage guest bytes first, including when source overlaps video RAM.
        uint8_t staged[NOVA_TEXT_BYTES];
        for(size_t i=0;i<count*stride;i++)
            staged[i]=nova_read8(v,v->seg[NOVA_ES],(uint16_t)(off+i));
        for(size_t i=0;i<count;i++){
            size_t pos=NOVA_TEXT_ADDRESS+(cell+i)*2u;
            v->ram[pos]=staged[i*stride];
            v->ram[pos+1u]=stride==2?staged[i*stride+1u]:get8(v,3);
        }
        if((mode&1u)&&count){
            cell+=count;
            if(cell==total)cell=total-1u;
            v->cursor_row=(uint8_t)(cell/NOVA_TEXT_COLS);
            v->cursor_col=(uint8_t)(cell%NOVA_TEXT_COLS);
            video_bda(v);
        }
        return NOVA_BUDGET;
    }
    if(fn==0x0f){
        v->regs[NOVA_AX]=(uint16_t)(((v->video_mode==0x13?40u:NOVA_TEXT_COLS)<<8)|v->video_mode);set8(v,7,0);return NOVA_BUDGET;
    }
    if(fn==0x0e&&v->video_mode==3){
        uint8_t glyph=get8(v,0);
        enum nova_result r=output(v,0xe9,glyph);
        if(r==NOVA_BUDGET)text_teletype(v,glyph);
        return r;
    }
    return NOVA_UNSUPPORTED;
}
static uint16_t clamp16(uint16_t x,uint16_t low,uint16_t high){
    return x<low?low:x>high?high:x;
}
static enum nova_result mouse_bios(nova_vm *v){
    switch(v->regs[NOVA_AX]){
    case 0:mouse_reset(v);v->regs[NOVA_AX]=0xffff;v->regs[NOVA_BX]=3;break;
    case 3:v->regs[NOVA_BX]=v->mouse_buttons;v->regs[NOVA_CX]=v->mouse_x;v->regs[NOVA_DX]=v->mouse_y;break;
    case 4:
        v->mouse_x=clamp16(v->regs[NOVA_CX],v->mouse_min_x,v->mouse_max_x);
        v->mouse_y=clamp16(v->regs[NOVA_DX],v->mouse_min_y,v->mouse_max_y);break;
    case 7:case 8:{
        uint16_t low=v->regs[NOVA_CX],high=v->regs[NOVA_DX];
        if(low>high)return NOVA_UNSUPPORTED;
        if(v->regs[NOVA_AX]==7){v->mouse_min_x=low;v->mouse_max_x=high;v->mouse_x=clamp16(v->mouse_x,low,high);}
        else {v->mouse_min_y=low;v->mouse_max_y=high;v->mouse_y=clamp16(v->mouse_y,low,high);}
        break;
    }
    default:return NOVA_UNSUPPORTED;
    }
    return NOVA_BUDGET;
}
static enum nova_result keyboard_bios(nova_vm *v){
    uint8_t fn=get8(v,4);
    if(fn==0||fn==0x10){
        if(!v->key_count)return NOVA_WAIT_INPUT;
        v->regs[NOVA_AX]=v->keys[v->key_head];
        v->key_head=(v->key_head+1)%NOVA_KEY_CAPACITY;v->key_count--;return NOVA_BUDGET;
    }
    // INT 16h AH=05h: enqueue a guest-supplied scan/ASCII pair.
    // Return AL=1 on a full queue; do not alter the existing entries.
    if(fn==5){
        if(v->key_count>=NOVA_KEY_CAPACITY){set8(v,0,1);return NOVA_BUDGET;}
        size_t tail=(v->key_head+v->key_count)%NOVA_KEY_CAPACITY;
        v->keys[tail]=v->regs[NOVA_CX];v->key_count++;
        set8(v,0,0);return NOVA_BUDGET;
    }
    // INT 16h AH=02h: read guest BIOS keyboard modifier flags.
    if(fn==2){set8(v,0,v->ram[0x417]);return NOVA_BUDGET;}
    // Extended BIOS keyboard shift status, taken solely from guest BDA.
    // AH: left Ctrl/Alt, right Ctrl/Alt, lock keys held, SysRq held.
    // The host key queue does not synthesize modifier state.
    if(fn==0x12){
        uint8_t held=v->ram[0x418], enhanced=v->ram[0x496];
        set8(v,0,v->ram[0x417]);
        set8(v,4,(uint8_t)((held&0x73u)|(enhanced&0x0cu)|((held&4u)<<5)));
        return NOVA_BUDGET;
    }
    if(fn==1||fn==0x11){
        if(!v->key_count)v->flags|=ZF;
        else {v->flags&=(uint16_t)~ZF;v->regs[NOVA_AX]=v->keys[v->key_head];}
        return NOVA_BUDGET;
    }
    return NOVA_UNSUPPORTED;
}
// Minimal synthetic BIOS services. Disk reads never expose host files or devices.
// Geometry is fixed to 16 heads and 63 sectors; the final cylinder can be partial.
static void disk_status(nova_vm *v,uint8_t status) {
    v->ram[0x474]=status; // BIOS hard-disk last operation status.
    set8(v,4,status);
    if(status)v->flags|=CF;else v->flags&=(uint16_t)~CF;
}
static bool disk_transfer(nova_vm *v,uint64_t lba,unsigned count,uint16_t seg,uint16_t off,bool write) {
    if(!v->disk || (write&&!v->disk_writable) || !count || count>127 || lba>=v->disk_len/512 ||
       count>v->disk_len/512-lba || (uint32_t)off+count*512u>65536u)
        return false;
    size_t start=physical(seg,off), bytes=count*512u;
    // Reject physical wrap and DMA crossing a 64KiB physical boundary.
    if(bytes>NOVA_RAM_SIZE-start || (start&0xffffu)+bytes>65536u)return false;
    if(write){
        memcpy(v->disk_writable+(size_t)lba*512u,v->ram+start,bytes);
        for(size_t i=(size_t)lba;i<(size_t)lba+count;i++)
            v->disk_dirty[i/8u]|=(uint8_t)(1u<<(i%8u));
    }else memcpy(v->ram+start,v->disk+(size_t)lba*512u,bytes);
    return true;
}
// Keep the BIOS data area synchronized with the synthetic clock.
// The midnight byte remains set until the BIOS time service consumes it.
static void clock_publish(nova_vm *v){
    uint64_t total=v->clock_ticks-v->clock_base_instruction_tick+v->clock_base_day_tick;
    uint32_t ticks=(uint32_t)(total%0x1800b0u);
    for(unsigned i=0;i<4;i++)v->ram[0x46cu+i]=(uint8_t)(ticks>>(8u*i));
    uint64_t missed=total/0x1800b0u-v->clock_last_read_day;
    v->ram[0x470]=(uint8_t)(missed>255u?255u:missed);
}
// Advance synthetic device time independently of CPU execution.
void nova_timer_advance(nova_vm *v,uint32_t ticks){
    if(!ticks)return;
    v->clock_ticks+=ticks;
    clock_publish(v);
    v->timer_pending=true;
}
static enum nova_result bios(nova_vm *v,uint8_t irq) {
    if(irq==0x10)return video_bios(v);
    if(irq==0x16)return keyboard_bios(v);
    if(irq==0x33)return mouse_bios(v);
    if(irq==0x11){v->regs[NOVA_AX]=0x20;return NOVA_BUDGET;}
    if(irq==0x12){v->regs[NOVA_AX]=640;return NOVA_BUDGET;}
    // Deterministic BIOS clock, independent of host wall time.
    if(irq==0x1a){
        uint8_t fn=get8(v,4);
        uint64_t elapsed=v->clock_ticks-v->clock_base_instruction_tick;
        uint64_t total=elapsed+v->clock_base_day_tick;
        uint32_t day_ticks=(uint32_t)(total%0x1800b0u);
        if(fn==0){
            uint64_t day=total/0x1800b0u;
            uint64_t missed=day-v->clock_last_read_day;
            v->regs[NOVA_CX]=(uint16_t)(day_ticks>>16);
            v->regs[NOVA_DX]=(uint16_t)day_ticks;
            set8(v,0,(uint8_t)(missed>255u?255u:missed));
            v->clock_last_read_day=day;
        }else if(fn==1){
            uint32_t requested=((uint32_t)v->regs[NOVA_CX]<<16)|v->regs[NOVA_DX];
            if(requested>=0x1800b0u){v->flags|=CF;return NOVA_BUDGET;}
            v->clock_base_instruction_tick=v->clock_ticks;
            v->clock_base_day_tick=requested;
            v->clock_last_read_day=0;
        }else {v->flags|=CF;return NOVA_BUDGET;}
        clock_publish(v);
        v->flags&=(uint16_t)~CF;
        return NOVA_BUDGET;
    }
    if(irq==0x15){
        // No extended memory: the original machine has a 20-bit address bus.
        if(get8(v,4)==0x88){v->regs[NOVA_AX]=0;v->flags&=(uint16_t)~CF;}
        else if(v->regs[NOVA_AX]==0xe801){
            // E801 reports memory above 1 MiB, in KiB and 64 KiB blocks.
            // This interpreter exposes neither range.
            v->regs[NOVA_AX]=0;
            v->regs[NOVA_BX]=0;
            v->regs[NOVA_CX]=0;
            v->regs[NOVA_DX]=0;
            v->flags&=(uint16_t)~CF;
        }
        else if(v->regs[NOVA_AX]==0x2402){
            // A20 is permanently masked by the 20-bit guest address model.
            v->regs[NOVA_AX]=0;
            v->flags&=(uint16_t)~CF;
        }else if(v->regs[NOVA_AX]==0x2403){
            // No supported A20 switching mechanism is exposed.
            v->regs[NOVA_AX]=0;v->regs[NOVA_BX]=0;
            v->flags&=(uint16_t)~CF;
        }else if(v->regs[NOVA_AX]==0x2400){
            v->regs[NOVA_AX]=0;v->flags&=(uint16_t)~CF;
        }
        else {set8(v,4,0x86);v->flags|=CF;}
        return NOVA_BUDGET;
    }
    if(irq!=0x13)return NOVA_UNSUPPORTED;
    uint8_t fn=get8(v,4);
    if(!v->disk || get8(v,2)!=0x80){set8(v,0,0);disk_status(v,1);return NOVA_BUDGET;}
    if(fn==1){
        // Return previous hard disk operation status without clearing it.
        uint8_t status=v->ram[0x474];
        set8(v,4,status);
        if(status)v->flags|=CF;else v->flags&=(uint16_t)~CF;
        return NOVA_BUDGET;
    }
    if(fn==0){set8(v,0,0);disk_status(v,0);return NOVA_BUDGET;}
    if(fn==2||fn==3){
        bool write=fn==3;
        if(write&&!v->disk_writable){set8(v,0,0);disk_status(v,3);return NOVA_BUDGET;}
        unsigned count=get8(v,0), cl=get8(v,1), ch=get8(v,5), head=get8(v,6);
        unsigned cyl=ch|((cl&0xc0u)<<2), sector=cl&63u;
        uint64_t lba=((uint64_t)cyl*16u+head)*63u+sector-1u;
        bool valid=sector>0 && head<16 && count<=64u-sector &&
          disk_transfer(v,lba,count,v->seg[NOVA_ES],v->regs[NOVA_BX],write);
        set8(v,0,valid?(uint8_t)count:0);disk_status(v,valid?0:4);return NOVA_BUDGET;
    }
    // Verify CHS sectors on the in-memory disk without touching guest RAM.
    if(fn==4){
        unsigned count=get8(v,0),cl=get8(v,1),head=get8(v,6);
        unsigned cyl=get8(v,5)|((cl&0xc0u)<<2),sector=cl&63u;
        uint64_t lba=((uint64_t)cyl*16u+head)*63u+sector-1u;
        size_t sectors=v->disk_len/512u;
        bool valid=sector>0&&head<16&&count>0&&count<=64u-sector&&
            lba<sectors&&count<=sectors-lba;
        set8(v,0,valid?(uint8_t)count:0);
        disk_status(v,valid?0:4);return NOVA_BUDGET;
    }
    // Legacy CHS seek: validate the addressed sector on the memory-backed disk.
    // The virtual disk has no physical head movement or DMA.
    if(fn==0x0c){
        unsigned cl=get8(v,1),head=get8(v,6);
        unsigned cyl=get8(v,5)|((cl&0xc0u)<<2),sector=cl&63u;
        uint64_t base=((uint64_t)cyl*16u+head)*63u;
        bool valid=sector>0&&head<16&&base+sector-1u<v->disk_len/512u;
        disk_status(v,valid?0:4);return NOVA_BUDGET;
    }
    if(fn==8){
        size_t sectors=v->disk_len/512u;
        if(!sectors){disk_status(v,4);return NOVA_BUDGET;}
        size_t last=(sectors-1u)/(16u*63u);
        unsigned maxc=last>1023u?1023u:(unsigned)last;
        set8(v,5,(uint8_t)maxc);set8(v,1,(uint8_t)(63u|((maxc>>2)&0xc0u)));
        set8(v,6,15);set8(v,2,1);disk_status(v,0);return NOVA_BUDGET;
    }
    // Legacy fixed-disk type and exact capacity in 512-byte sectors.
    if(fn==0x15){
        uint64_t capacity=v->disk_len/512u;
        if(capacity>UINT32_MAX){disk_status(v,1);return NOVA_BUDGET;}
        uint32_t sectors=(uint32_t)capacity;
        v->regs[NOVA_CX]=(uint16_t)(sectors>>16);
        v->regs[NOVA_DX]=(uint16_t)sectors;
        disk_status(v,0);
        set8(v,4,3); // Fixed disk present; CX:DX contains capacity.
        return NOVA_BUDGET;
    }
    if(fn==0x41 && v->regs[NOVA_BX]==0x55aa){
        v->regs[NOVA_BX]=0xaa55;v->regs[NOVA_CX]=5;disk_status(v,0);set8(v,4,0x30);return NOVA_BUDGET;
    }
    if(fn==0x48){
        // EDD 1.x drive parameter packet, 26 bytes; no host disk information.
        uint16_t seg=v->seg[NOVA_DS],off=v->regs[NOVA_SI];
        const unsigned packet_size=26;
        size_t start=physical(seg,off);
        if((uint32_t)off+packet_size>65536u||start+packet_size>NOVA_RAM_SIZE||
           read16(v,seg,off)<packet_size){disk_status(v,1);return NOVA_BUDGET;}
        uint8_t packet[26]={26,0};
        uint32_t cylinders=(uint32_t)((v->disk_len/512u+1007u)/1008u);
        uint64_t sectors=v->disk_len/512u;
        // Geometry is synthetic and may contain a partial last cylinder.
        for(unsigned i=0;i<4;i++)packet[4+i]=(uint8_t)(cylinders>>(8u*i));
        packet[8]=16;packet[12]=63;
        for(unsigned i=0;i<8;i++)packet[16+i]=(uint8_t)(sectors>>(8u*i));
        packet[24]=0;packet[25]=2; // 512-byte logical sectors
        memcpy(v->ram+start,packet,sizeof(packet));
        disk_status(v,0);return NOVA_BUDGET;
    }
    // EDD verify: validate the LBA range without DMA or disk mutation.
    if(fn==0x47){
        // EDD seek is a range check for a memory-backed disk; no host I/O.
        uint16_t seg=v->seg[NOVA_DS],off=v->regs[NOVA_SI];
        if(off>0xfff0u||nova_read8(v,seg,off)!=16||
           nova_read8(v,seg,(uint16_t)(off+1))!=0){
            disk_status(v,1);return NOVA_BUDGET;
        }
        uint64_t lba=0;
        for(unsigned i=0;i<8;i++)
            lba|=(uint64_t)nova_read8(v,seg,(uint16_t)(off+8+i))<<(8u*i);
        disk_status(v,lba<v->disk_len/512u?0:4);
        return NOVA_BUDGET;
    }
    if(fn==0x44){
        uint16_t seg=v->seg[NOVA_DS],off=v->regs[NOVA_SI];
        if(off>0xfff0u||nova_read8(v,seg,off)!=16||
           nova_read8(v,seg,(uint16_t)(off+1))!=0){
            disk_status(v,1);return NOVA_BUDGET;
        }
        unsigned count=read16(v,seg,(uint16_t)(off+2));
        uint64_t lba=0;
        for(unsigned i=0;i<8;i++)
            lba|=(uint64_t)nova_read8(v,seg,(uint16_t)(off+8+i))<<(8u*i);
        uint64_t sectors=v->disk_len/512u;
        bool valid=count>0&&count<=127u&&lba<sectors&&count<=sectors-lba;
        if(!valid)write16(v,seg,(uint16_t)(off+2),0);
        disk_status(v,valid?0:4);return NOVA_BUDGET;
    }
    if(fn==0x42||fn==0x43){
        bool write=fn==0x43;
        uint16_t seg=v->seg[NOVA_DS], off=v->regs[NOVA_SI];
        if(off>0xfff0u || nova_read8(v,seg,off)!=16 || nova_read8(v,seg,(uint16_t)(off+1))!=0){
            disk_status(v,1);return NOVA_BUDGET;
        }
        unsigned count=read16(v,seg,(uint16_t)(off+2));
        uint16_t dst=read16(v,seg,(uint16_t)(off+4)), ds=read16(v,seg,(uint16_t)(off+6));
        uint64_t lba=0;for(unsigned i=0;i<8;i++)lba|=(uint64_t)nova_read8(v,seg,(uint16_t)(off+8+i))<<(8*i);
        uint8_t status=0;
        if(write&&!v->disk_writable)status=3;
        else if(write&&(get8(v,0)&~1u))status=1;
        else if(!disk_transfer(v,lba,count,ds,dst,write))status=4;
        if(status)write16(v,seg,(uint16_t)(off+2),0);
        disk_status(v,status);return NOVA_BUDGET;
    }
    set8(v,0,0);disk_status(v,1);return NOVA_BUDGET;
}
static bool condition(const nova_vm *v,unsigned code){
    bool cf=(v->flags&CF)!=0,zf=(v->flags&ZF)!=0,sf=(v->flags&SF)!=0,
         of=(v->flags&OF)!=0,pf=(v->flags&PF)!=0;
    bool b=false;
    switch(code>>1){case 0:b=of;break;case 1:b=cf;break;case 2:b=zf;break;
    case 3:b=cf||zf;break;case 4:b=sf;break;case 5:b=pf;break;
    case 6:b=sf!=of;break;case 7:b=zf||sf!=of;break;}
    return b!=((code&1u)!=0);
}
enum nova_result nova_run(nova_vm *v,uint64_t budget) {
    if(v->halted && (!budget || v->irq_shadow || !v->timer_pending ||
       v->timer_in_service || (v->pic_mask&1u) || !(v->flags&IF) ||
       !(read16(v,0,32)||read16(v,0,34))))return NOVA_HALTED;
    for(uint64_t n=0;n<budget;n++){
        // Deliver a coalesced virtual IRQ0 only at an instruction boundary.
        // The fixed legacy vector is 8; no host interrupt or I/O is involved.
        if(v->irq_shadow)v->irq_shadow--;
        else if(v->timer_pending&&!v->timer_in_service&&!(v->pic_mask&1u)&&(v->flags&IF)){
            uint16_t target=read16(v,0,32),seg=read16(v,0,34);
            if(target||seg){
                push(v,v->flags);push(v,v->seg[NOVA_CS]);push(v,v->ip);
                v->flags&=(uint16_t)~(IF|0x100u);
                v->seg[NOVA_CS]=seg;v->ip=target;
                v->timer_pending=false;v->timer_in_service=true;
                v->halted=false;
            }
        }
        uint16_t start=v->ip;
        uint8_t op=fetch8(v);v->instructions++;
        if(!v->external_clock && (v->instructions%65536u)==0)nova_timer_advance(v,1);
        int override=-1;
        // Bounded prefix decoding. Each repeated string element consumes budget.
        uint8_t repeat=0;
        unsigned prefixes=0;
        while(op==0x26||op==0x2e||op==0x36||op==0x3e||op==0xf2||op==0xf3){
            if(++prefixes>14)goto unsupported;
            if(op==0xf2||op==0xf3)repeat=op;
            else override=(op>>3)&3;
            op=fetch8(v);
        }
        if(repeat && !(op>=0xa4&&op<=0xaf&&op!=0xa8&&op!=0xa9))goto unsupported;
        if(op>=0xa4&&op<=0xaf&&op!=0xa8&&op!=0xa9){
            if(repeat&&!v->regs[NOVA_CX])continue;
            bool word=(op&1)!=0;
            unsigned kind=op&0xfeu;
            uint16_t ds=v->seg[override<0?NOVA_DS:(unsigned)override];
            uint16_t es=v->seg[NOVA_ES];
            operand src={.segment=ds,.offset=v->regs[NOVA_SI]};
            operand dst={.segment=es,.offset=v->regs[NOVA_DI]};
            operand acc={.reg=true,.index=NOVA_AX};
            if(kind==0xa4)write_operand(v,dst,word,read_operand(v,src,word));
            else if(kind==0xa6)(void)alu(v,read_operand(v,src,word),read_operand(v,dst,word),word?16:8,true);
            else if(kind==0xaa)write_operand(v,dst,word,read_operand(v,acc,word));
            else if(kind==0xac)write_operand(v,acc,word,read_operand(v,src,word));
            else if(kind==0xae)(void)alu(v,read_operand(v,acc,word),read_operand(v,dst,word),word?16:8,true);
            int delta=word?2:1;
            if(v->flags&DF)delta=-delta;
            if(kind==0xa4||kind==0xa6||kind==0xac)v->regs[NOVA_SI]=(uint16_t)(v->regs[NOVA_SI]+delta);
            if(kind!=0xac)v->regs[NOVA_DI]=(uint16_t)(v->regs[NOVA_DI]+delta);
            if(repeat){
                v->regs[NOVA_CX]--;
                bool compare=kind==0xa6||kind==0xae;
                bool again=!compare||((v->flags&ZF)!=0)==(repeat==0xf3);
                if(v->regs[NOVA_CX]&&again)v->ip=start;
            }
            continue;
        }
        if(op>=0xb0&&op<=0xb7){set8(v,op-0xb0,fetch8(v));continue;}
        if(op>=0xb8&&op<=0xbf){v->regs[op-0xb8]=fetch16(v);continue;}
        if(op>=0x50&&op<=0x57){push(v,v->regs[op-0x50]);continue;}
        if(op>=0x58&&op<=0x5f){v->regs[op-0x58]=pop(v);continue;}
        if((op>=0x88&&op<=0x8b)||(op<=0x03)||(op>=0x08&&op<=0x0b)||(op>=0x20&&op<=0x23)||(op>=0x10&&op<=0x13)||(op>=0x18&&op<=0x1b)||(op>=0x28&&op<=0x2b)||(op>=0x30&&op<=0x33)||(op>=0x38&&op<=0x3b)){
            uint8_t m=fetch8(v);bool word=(op&1)!=0, to_reg=(op&2)!=0;
            operand rm=decode_rm(v,m,override), reg={.reg=true,.index=(m>>3)&7u};
            operand dst=to_reg?reg:rm,src=to_reg?rm:reg;
            uint16_t x=read_operand(v,src,word), y=read_operand(v,dst,word);
            uint8_t group=op&0xfcu;
            if(group==0x88)write_operand(v,dst,word,x);
            else if(group==0x10||group==0x18)write_operand(v,dst,word,alu_carry(v,y,x,word?16:8,group==0x18,(v->flags&CF)!=0));
            else if(group==0x08||group==0x20||group==0x30)write_operand(v,dst,word,logic_flags(v,(uint16_t)(group==0x08?(y|x):group==0x20?(y&x):(y^x)),word));
            else {uint16_t r=alu(v,y,x,word?16:8,group!=0x00);if(group!=0x38)write_operand(v,dst,word,r);}
            continue;
        }
        if(op>=0x40&&op<=0x4f){
            unsigned reg=op&7u;uint16_t carry=v->flags&CF;
            v->regs[reg]=alu(v,v->regs[reg],1,16,op>=0x48);
            v->flags=(uint16_t)((v->flags&~CF)|carry);continue;
        }
        if(op>=0x70&&op<=0x7f){int8_t d=(int8_t)fetch8(v);if(condition(v,op&15u))v->ip=(uint16_t)(v->ip+d);continue;}
        switch(op){
        case 0xfa:v->flags&=(uint16_t)~IF;break;
        case 0xfb:v->flags|=IF;v->irq_shadow=1;break;
        case 0xf8:v->flags&=(uint16_t)~CF;break;
        case 0xf9:v->flags|=CF;break;
        case 0x9c:push(v,v->flags);break;
        case 0x9d:v->flags=(uint16_t)(pop(v)|2u);break;
        case 0xea:{uint16_t target=fetch16(v),seg=fetch16(v);v->ip=target;v->seg[NOVA_CS]=seg;break;}
        case 0xcf:{
            v->ip=pop(v);v->seg[NOVA_CS]=pop(v);v->flags=(uint16_t)(pop(v)|2u);break;
        }
        // INT1 (ICEBP): debug trap, with return IP after the instruction.
        case 0xf1:
        case 0xcc:case 0xce:{
            if(op==0xce&&!(v->flags&OF))break;
            uint16_t vector=(uint16_t)((op==0xf1?1u:op==0xcc?3u:4u)*4u);
            uint16_t target=read16(v,0,vector),seg=read16(v,0,(uint16_t)(vector+2));
            if(!target&&!seg)goto unsupported;
            push(v,v->flags);push(v,v->seg[NOVA_CS]);push(v,v->ip);
            v->flags&=(uint16_t)~(IF|0x100u);v->seg[NOVA_CS]=seg;v->ip=target;break;
        }
        case 0xcd:{uint8_t irq=fetch8(v);
            uint16_t vector=(uint16_t)(irq*4u);
            uint16_t target=read16(v,0,vector),seg=read16(v,0,(uint16_t)(vector+2));
            if(target||seg){
                push(v,v->flags);push(v,v->seg[NOVA_CS]);push(v,v->ip);
                v->flags&=(uint16_t)~(IF|0x100u);v->seg[NOVA_CS]=seg;v->ip=target;break;
            }
            enum nova_result r=bios(v,irq);if(r==NOVA_UNSUPPORTED)goto unsupported;if(r!=NOVA_BUDGET){v->ip=start;return r;}break;}

        // Immediate arithmetic group: byte, word, and sign-extended byte.
        case 0x80: case 0x81: case 0x83:{
            uint8_t m=fetch8(v);unsigned group=(m>>3)&7u;
            bool word=op!=0x80;operand dst=decode_rm(v,m,override);
            uint16_t x=op==0x81?fetch16(v):op==0x83?(uint16_t)(int16_t)(int8_t)fetch8(v):fetch8(v);
            uint16_t y=read_operand(v,dst,word),r;
            switch(group){
            case 0:r=alu(v,y,x,word?16:8,false);break;
            case 1:r=logic_flags(v,(uint16_t)(y|x),word);break;
            case 2:case 3:r=alu_carry(v,y,x,word?16:8,group==3,(v->flags&CF)!=0);break;
            case 4:r=logic_flags(v,(uint16_t)(y&x),word);break;
            case 5:case 7:r=alu(v,y,x,word?16:8,true);break;
            default:r=logic_flags(v,(uint16_t)(y^x),word);break;
            }
            if(group!=7)write_operand(v,dst,word,r);
            break;
        }
        // Indirect control transfers and stack operands (real mode).
        case 0xff:{
            uint8_t m=fetch8(v);unsigned group=(m>>3)&7u;
            operand rm=decode_rm(v,m,override);
            if(group==7||((group==3||group==5)&&rm.reg))goto unsupported;
            uint16_t target=read_operand(v,rm,true);
            if(group<=1){
                uint16_t carry=v->flags&CF;
                write_operand(v,rm,true,alu(v,target,1,16,group==1));
                v->flags=(uint16_t)((v->flags&~CF)|carry);
            }else if(group==2){push(v,v->ip);v->ip=target;}
            else if(group==3||group==5){
                uint16_t seg=read16(v,rm.segment,(uint16_t)(rm.offset+2));
                if(group==3){push(v,v->seg[NOVA_CS]);push(v,v->ip);}
                v->seg[NOVA_CS]=seg;v->ip=target;
            }else if(group==4)v->ip=target;
            else push(v,target);
            break;
        }
        case 0x8f:{
            uint8_t m=fetch8(v);if(((m>>3)&7u)!=0)goto unsupported;
            operand rm=decode_rm(v,m,override);
            write_operand(v,rm,true,pop(v));break;
        }
        // Signed and unsigned multiply/divide. Widen before division to avoid host overflow.
        case 0xf6:case 0xf7:{
            uint8_t m=fetch8(v);unsigned group=(m>>3)&7u;
            bool word=op==0xf7;
            if(group==1)goto unsupported;
            operand rm=decode_rm(v,m,override);
            if(group==0){
                uint16_t immediate=word?fetch16(v):fetch8(v);
                (void)logic_flags(v,(uint16_t)(read_operand(v,rm,word)&immediate),word);
                break;
            }
            uint32_t x=read_operand(v,rm,word);
            if(group==2){
                write_operand(v,rm,word,(uint16_t)~x);
                break;
            }
            if(group==3){
                write_operand(v,rm,word,alu(v,0,(uint16_t)x,word?16:8,true));
                break;
            }
            uint32_t base=word?65536u:256u;
            uint32_t acc=word?v->regs[NOVA_AX]:get8(v,0);
            int64_t sx=x>=base/2?(int64_t)x-base:x;
            int64_t sa=acc>=base/2?(int64_t)acc-base:acc;
            if(group==4||group==5){
                int64_t product=group==4?(int64_t)x*acc:sx*sa;
                uint32_t bits=(uint32_t)product;
                v->regs[NOVA_AX]=(uint16_t)bits;
                if(word)v->regs[NOVA_DX]=(uint16_t)(bits>>16);
                v->flags&=(uint16_t)~(CF|OF);
                if(group==4?product>=base:(product<-(int64_t)(base/2)||product>=(int64_t)(base/2)))v->flags|=CF|OF;
            }else{
                uint32_t raw=word?((uint32_t)v->regs[NOVA_DX]<<16)|v->regs[NOVA_AX]:v->regs[NOVA_AX];
                int64_t modulus=(int64_t)base*base;
                int64_t dividend=raw, divisor=x;
                if(group==7){if(dividend>=modulus/2)dividend-=modulus;divisor=sx;}
                int64_t q=0,r=0;
                bool fault=divisor==0;
                if(!fault){
                    q=dividend/divisor;r=dividend%divisor;
                    fault=group==6?(q<0||q>=base):(q<-(int64_t)(base/2)||q>=(int64_t)(base/2));
                }
                if(fault){
                    uint16_t target=read16(v,0,0),seg=read16(v,0,2);
                    if(!target&&!seg)goto unsupported;
                    push(v,v->flags);push(v,v->seg[NOVA_CS]);push(v,start);
                    v->flags&=(uint16_t)~(IF|0x100u);v->seg[NOVA_CS]=seg;v->ip=target;
                    break;
                }
                if(word){v->regs[NOVA_AX]=(uint16_t)q;v->regs[NOVA_DX]=(uint16_t)r;}
                else {set8(v,0,(uint8_t)q);set8(v,4,(uint8_t)r);}
            }
            break;
        }
        // Bounded 286-style shift counts; undefined flags are preserved where possible.
        case 0xc0:case 0xc1:case 0xd0:case 0xd1:case 0xd2:case 0xd3:{
            uint8_t m=fetch8(v);unsigned group=(m>>3)&7u;
            bool word=(op&1)!=0;
            // Undocumented x86 group-2 /6 is an alias for SAL/SHL.
            if(group==6)group=4;
            operand rm=decode_rm(v,m,override);
            unsigned count=(op==0xc0||op==0xc1)?fetch8(v):(op==0xd2||op==0xd3)?get8(v,1):1u;
            count&=31u;
            if(!count)break;
            unsigned sign=word?0x8000u:0x80u,mask=word?0xffffu:0xffu;
            unsigned x=read_operand(v,rm,word),original=x,carry=0;
            uint16_t old=v->flags;
            if(group<4){
                unsigned width=word?16u:8u;
                unsigned steps=count%(width+(group>=2?1u:0u));
                carry=(old&CF)!=0;
                // Full-width ROL/ROR still update CF; full carry-ring rotations do not.
                if(!steps && group>=2)break;
                if(!steps)steps=width;
                for(unsigned i=0;i<steps;i++){
                    unsigned next;
                    if(group==0||group==2){
                        next=(x&sign)!=0;
                        x=((x<<1)&mask)|(group==0?next:carry);
                    }else{
                        next=x&1u;
                        x=(x>>1)|((group==1?next:carry)?sign:0u);
                    }
                    carry=next;
                }
                v->flags=(uint16_t)((old&~CF)|(carry?CF:0));
                if(count==1){
                    bool overflow=group==0||group==2?
                        ((x&sign)!=0)!=(carry!=0):
                        ((x&sign)!=0)!=((x&(sign>>1))!=0);
                    v->flags=(uint16_t)((v->flags&~OF)|(overflow?OF:0));
                }
                write_operand(v,rm,word,(uint16_t)x);break;
            }
            for(unsigned i=0;i<count;i++){
                if(group==4){carry=(x&sign)!=0;x=(x<<1)&mask;}
                else {carry=x&1u;x=(x>>1)|(group==7?(x&sign):0u);}
            }
            (void)logic_flags(v,(uint16_t)x,word);
            v->flags|=(uint16_t)(old&AF);
            if(carry)v->flags|=CF;
            if(count==1){
                if(group==4?((x&sign)!=0)!= (carry!=0):group==5&&(original&sign)!=0)v->flags|=OF;
            }else v->flags|=(uint16_t)(old&OF);
            write_operand(v,rm,word,(uint16_t)x);break;
        }
        case 0x84: case 0x85:{
            uint8_t m=fetch8(v);bool word=op==0x85;
            operand rm=decode_rm(v,m,override),reg={.reg=true,.index=(m>>3)&7u};
            (void)logic_flags(v,(uint16_t)(read_operand(v,rm,word)&read_operand(v,reg,word)),word);
            break;
        }
        case 0xa8:case 0xa9:{
            bool word=op==0xa9;uint16_t x=word?fetch16(v):fetch8(v);
            (void)logic_flags(v,(uint16_t)(v->regs[NOVA_AX]&x),word);break;
        }
        case 0x8c: case 0x8e:{
            uint8_t m=fetch8(v);unsigned s=(m>>3)&7u;
            if(s>3||(op==0x8e&&s==NOVA_CS))goto unsupported;
            operand rm=decode_rm(v,m,override);
            if(op==0x8c)write_operand(v,rm,true,v->seg[s]);else {v->seg[s]=read_operand(v,rm,true);if(s==NOVA_SS)v->irq_shadow=1;}
            break;
        }
        case 0x8d:{
            uint8_t m=fetch8(v);operand rm=decode_rm(v,m,override);
            if(rm.reg)goto unsupported;
            v->regs[(m>>3)&7u]=rm.offset;break;
        }
        case 0xc6: case 0xc7:{
            uint8_t m=fetch8(v);if(((m>>3)&7u)!=0)goto unsupported;
            operand rm=decode_rm(v,m,override);bool word=op==0xc7;
            uint16_t x=word?fetch16(v):fetch8(v);write_operand(v,rm,word,x);break;
        }
        case 0xa0: case 0xa1: case 0xa2: case 0xa3:{
            bool word=(op&1)!=0;operand mem={.segment=v->seg[override<0?NOVA_DS:(unsigned)override],.offset=fetch16(v)};
            operand acc={.reg=true,.index=NOVA_AX};
            if(op&2)write_operand(v,mem,word,read_operand(v,acc,word));
            else write_operand(v,acc,word,read_operand(v,mem,word));
            break;
        }
        case 0xfc:v->flags&=(uint16_t)~DF;break;
        case 0xfd:v->flags|=DF;break;
        case 0xe0:case 0xe1:case 0xe2:case 0xe3:{
            int8_t d=(int8_t)fetch8(v);
            bool take;
            if(op==0xe3)take=v->regs[NOVA_CX]==0;
            else {
                v->regs[NOVA_CX]--;
                take=v->regs[NOVA_CX]!=0 &&
                    (op==0xe2||((v->flags&ZF)!=0)==(op==0xe1));
            }
            if(take)v->ip=(uint16_t)(v->ip+d);
            break;
        }
        // BOUND: signed word bounds in guest memory; fault returns to instruction start.
        case 0x62:{
            uint8_t m=fetch8(v);
            operand rm=decode_rm(v,m,override);
            if(rm.reg)goto unsupported;
            uint16_t raw=v->regs[(m>>3)&7u];
            uint16_t lo=read16(v,rm.segment,rm.offset);
            uint16_t hi=read16(v,rm.segment,(uint16_t)(rm.offset+2));
            // Bias unsigned words to preserve signed ordering without implementation-defined casts.
            if((raw^0x8000u)<(lo^0x8000u)||(raw^0x8000u)>(hi^0x8000u)){
                uint16_t target=read16(v,0,20),seg=read16(v,0,22);
                if(!target&&!seg)goto unsupported;
                push(v,v->flags);push(v,v->seg[NOVA_CS]);push(v,start);
                v->flags&=(uint16_t)~(IF|0x100u);
                v->seg[NOVA_CS]=seg;v->ip=target;
            }
            break;
        }
        case 0x60:{
            uint16_t sp=v->regs[NOVA_SP];
            for(unsigned i=0;i<8;i++)push(v,i==NOVA_SP?sp:v->regs[i]);
            break;
        }
        case 0x61:{
            for(unsigned i=8;i>0;i--){
                uint16_t value=pop(v);
                if(i-1!=NOVA_SP)v->regs[i-1]=value;
            }
            break;
        }
        // ENTER: bounded nesting, 16-bit stack and frame offsets.
        case 0xc8:{
            uint16_t allocation=fetch16(v);
            unsigned level=fetch8(v)&31u;
            uint16_t bp=v->regs[NOVA_BP];
            push(v,bp);
            uint16_t frame=v->regs[NOVA_SP];
            if(level){
                for(unsigned i=1;i<level;i++){
                    bp=(uint16_t)(bp-2);
                    push(v,read16(v,v->seg[NOVA_SS],bp));
                }
                push(v,frame);
            }
            v->regs[NOVA_BP]=frame;
            v->regs[NOVA_SP]=(uint16_t)(v->regs[NOVA_SP]-allocation);
            break;
        }
        // LES/LDS load a far pointer from guest memory, never a host pointer.
        case 0xc4:case 0xc5:{
            uint8_t m=fetch8(v);
            operand rm=decode_rm(v,m,override);
            if(rm.reg)goto unsupported;
            uint16_t offset=read16(v,rm.segment,rm.offset);
            uint16_t segment=read16(v,rm.segment,(uint16_t)(rm.offset+2));
            v->regs[(m>>3)&7u]=offset;
            v->seg[op==0xc4?NOVA_ES:NOVA_DS]=segment;
            break;
        }
        case 0xc9:v->regs[NOVA_SP]=v->regs[NOVA_BP];v->regs[NOVA_BP]=pop(v);break;
        case 0x0c:case 0x0d:case 0x24:case 0x25:case 0x34:case 0x35:{
            bool word=(op&1)!=0;
            operand acc={.reg=true,.index=NOVA_AX};
            uint16_t x=word?fetch16(v):fetch8(v),y=read_operand(v,acc,word);
            unsigned group=op&0xfcu;
            write_operand(v,acc,word,logic_flags(v,(uint16_t)(group==0x0c?(y|x):group==0x24?(y&x):(y^x)),word));break;
        }
        // Register exchanges and sign extension, without modifying flags.
        case 0x86:case 0x87:{
            uint8_t m=fetch8(v);bool word=op==0x87;
            operand rm=decode_rm(v,m,override),reg={.reg=true,.index=(m>>3)&7u};
            uint16_t a=read_operand(v,rm,word),b=read_operand(v,reg,word);
            write_operand(v,rm,word,b);write_operand(v,reg,word,a);break;
        }
        case 0x91:case 0x92:case 0x93:case 0x94:case 0x95:case 0x96:case 0x97:{
            unsigned r=op&7u;uint16_t a=v->regs[NOVA_AX];
            v->regs[NOVA_AX]=v->regs[r];v->regs[r]=a;break;
        }
        case 0x98:{
            uint16_t a=get8(v,0);v->regs[NOVA_AX]=(uint16_t)(a|((a&0x80u)?0xff00u:0u));break;
        }
        case 0x99:v->regs[NOVA_DX]=(v->regs[NOVA_AX]&0x8000u)?0xffffu:0u;break;
        case 0xf5:v->flags^=CF;break;
        case 0x9f:set8(v,4,(uint8_t)((v->flags&0xd5u)|2u));break;
        case 0x9e:v->flags=(uint16_t)((v->flags&~0xd5u)|(get8(v,4)&0xd5u)|2u);break;
        // AAM/AAD: unpacked decimal conversion with an explicit radix.
        case 0xd4:case 0xd5:{
            uint8_t radix=fetch8(v), al=get8(v,0), ah=get8(v,4);
            if(op==0xd4&&!radix){
                uint16_t target=read16(v,0,0),seg=read16(v,0,2);
                if(!target&&!seg)goto unsupported;
                push(v,v->flags);push(v,v->seg[NOVA_CS]);push(v,start);
                v->flags&=(uint16_t)~(IF|0x100u);
                v->seg[NOVA_CS]=seg;v->ip=target;
                break;
            }
            if(op==0xd4){
                set8(v,4,(uint8_t)(al/radix));
                al=(uint8_t)(al%radix);
            }else{
                al=(uint8_t)((unsigned)ah*radix+al);
                set8(v,4,0);
            }
            set8(v,0,al);
            uint16_t undefined=v->flags&(CF|AF|OF);
            (void)logic_flags(v,al,false);
            v->flags|=undefined;
            break;
        }
        // DAA/DAS: packed BCD adjustment after byte addition/subtraction.
        case 0x27:case 0x2f:{
            uint8_t old=get8(v,0), value=old;
            bool old_cf=(v->flags&CF)!=0, old_af=(v->flags&AF)!=0;
            bool low=(old&15u)>9u||old_af;
            bool high=old>0x99u||old_cf;
            bool carry=high||(op==0x2f&&low&&old<6u);
            uint16_t old_of=v->flags&OF;
            if(low)value=(uint8_t)(op==0x27?value+6:value-6);
            if(high)value=(uint8_t)(op==0x27?value+0x60:value-0x60);
            set8(v,0,value);
            (void)logic_flags(v,value,false);
            v->flags|=old_of;
            if(low)v->flags|=AF;
            if(carry)v->flags|=CF;
            break;
        }
        // AAA/AAS: unpacked BCD adjustment; undefined flags remain unchanged.
        case 0x37:case 0x3f:{
            bool adjust=(get8(v,0)&15u)>9u||(v->flags&AF)!=0;
            uint16_t ax=v->regs[NOVA_AX];
            if(adjust)ax=(uint16_t)(op==0x37?ax+0x106:ax-0x106);
            v->regs[NOVA_AX]=(uint16_t)(ax&0xff0fu);
            v->flags&=(uint16_t)~(AF|CF);
            if(adjust)v->flags|=AF|CF;
            break;
        }
        // XLAT: table lookup in guest memory, with segment override.
        case 0xd7:{
            uint16_t seg=v->seg[override<0?NOVA_DS:(unsigned)override];
            uint16_t offset=(uint16_t)(v->regs[NOVA_BX]+get8(v,0));
            set8(v,0,nova_read8(v,seg,offset));break;
        }
        // Byte INC/DEC preserve carry just like the word forms.
        case 0xfe:{
            uint8_t m=fetch8(v);unsigned group=(m>>3)&7u;
            if(group>1)goto unsupported;
            operand rm=decode_rm(v,m,override);
            uint16_t carry=v->flags&CF;
            uint16_t value=alu(v,read_operand(v,rm,false),1,8,group==1);
            write_operand(v,rm,false,value);
            v->flags=(uint16_t)((v->flags&~CF)|carry);break;
        }
        // Two-operand immediate signed multiply (16-bit real mode).
        case 0x69:case 0x6b:{
            uint8_t m=fetch8(v);
            operand rm=decode_rm(v,m,override);
            uint16_t raw=read_operand(v,rm,true);
            uint16_t imm=op==0x69?fetch16(v):(uint16_t)(int16_t)(int8_t)fetch8(v);
            int32_t a=raw>=32768u?(int32_t)raw-65536:(int32_t)raw;
            int32_t b=imm>=32768u?(int32_t)imm-65536:(int32_t)imm;
            int32_t product=a*b;
            v->regs[(m>>3)&7u]=(uint16_t)product;
            v->flags&=(uint16_t)~(CF|OF);
            if(product< -32768||product>32767)v->flags|=CF|OF;
            break;
        }
        // 386 real-mode near conditional branches and byte extension.
        case 0x0f:{
            uint8_t ext=fetch8(v);
            if(ext>=0x80&&ext<=0x8f){
                int16_t displacement=(int16_t)fetch16(v);
                if(condition(v,ext&15u))v->ip=(uint16_t)(v->ip+displacement);
            }else if(ext>=0x90&&ext<=0x9f){
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                write_operand(v,rm,false,condition(v,ext&15u)?1u:0u);
            }else if(ext==0x0b){
                // UD2 raises #UD at the faulting instruction, including prefixes.
                uint16_t target=read16(v,0,24),seg=read16(v,0,26);
                if(!target&&!seg)goto unsupported;
                push(v,v->flags);push(v,v->seg[NOVA_CS]);push(v,start);
                v->flags&=(uint16_t)~(IF|0x100u);
                v->seg[NOVA_CS]=seg;v->ip=target;
            }else if(ext==0x01){
                // SMSW exposes the modeled real-mode machine status.
                // LMSW may not enable protected mode until that mode is implemented.
                uint8_t m=fetch8(v);
                unsigned group=(m>>3)&7u;
                if(group!=4u)goto unsupported;
                operand rm=decode_rm(v,m,override);
                // PE, MP, EM and TS are clear in this restricted interpreter.
                write_operand(v,rm,true,0);
            }else if(ext==0x02||ext==0x03){
                // LAR/LSL are invalid in real mode; deliver #UD if installed.
                uint16_t target=read16(v,0,24),seg=read16(v,0,26);
                if(!target&&!seg)goto unsupported;
                push(v,v->flags);push(v,v->seg[NOVA_CS]);push(v,start);
                v->flags&=(uint16_t)~(IF|0x100u);
                v->seg[NOVA_CS]=seg;v->ip=target;
            }else if(ext==0x06){
                // CLTS clears CR0.TS; the modeled machine status already has TS clear.
                // Real mode permits this operation and no host CPU state is touched.
            }else if(ext==0xb2){
                // LSS loads a real-mode far pointer from memory, never a register.
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                if(rm.reg)goto unsupported;
                uint16_t offset=read16(v,rm.segment,rm.offset);
                uint16_t segment=read16(v,rm.segment,(uint16_t)(rm.offset+2));
                v->regs[(m>>3)&7u]=offset;
                v->seg[NOVA_SS]=segment;v->irq_shadow=1;
            }else if(ext==0x1f){
                // Multi-byte NOP: consume ModRM/displacement without reading memory.
                uint8_t m=fetch8(v);
                if((m&0x38u)!=0)goto unsupported;
                (void)decode_rm(v,m,override);
            }else if(ext>=0x40&&ext<=0x4f){
                // CMOVcc reads its source even when the condition is false.
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                uint16_t value=read_operand(v,rm,true);
                if(condition(v,ext&15u))v->regs[(m>>3)&7u]=value;
            }else if(ext==0xb6||ext==0xbe){
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                uint16_t value=read_operand(v,rm,false);
                if(ext==0xbe&&(value&0x80u))value|=0xff00u;
                v->regs[(m>>3)&7u]=value;
            }else if(ext==0xa4||ext==0xa5||ext==0xac||ext==0xad){
                // SHLD/SHRD, 16-bit operands. Reject undefined counts above 16.
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                unsigned count=((ext&1u)?get8(v,1):fetch8(v))&31u;
                if(count>16u)goto unsupported;
                if(count){
                    uint32_t dst=read_operand(v,rm,true);
                    uint32_t src=v->regs[(m>>3)&7u];
                    bool right=(ext&8u)!=0;
                    uint16_t result=(uint16_t)(right?
                        ((dst>>count)|(src<<(16u-count))):
                        ((dst<<count)|(src>>(16u-count))));
                    bool carry=right?((dst>>(count-1u))&1u)!=0:
                        ((dst>>(16u-count))&1u)!=0;
                    uint16_t old=v->flags;
                    (void)logic_flags(v,result,true);
                    v->flags|=(uint16_t)(old&AF);
                    if(carry)v->flags|=CF;
                    if(count==1u){
                        if(((dst^result)&0x8000u)!=0)v->flags|=OF;
                    }else v->flags|=(uint16_t)(old&OF);
                    write_operand(v,rm,true,result);
                }
            }else if(ext==0xa3||ext==0xab||ext==0xb3||ext==0xbb||ext==0xba){
                // BT/BTS/BTR/BTC: signed register offsets address a memory bit string.
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                unsigned kind;
                unsigned bit;
                if(ext==0xba){
                    kind=(m>>3)&7u;
                    if(kind<4u)goto unsupported;
                    bit=fetch8(v)&15u;
                }else{
                    kind=ext==0xa3?4u:ext==0xab?5u:ext==0xb3?6u:7u;
                    uint16_t index=v->regs[(m>>3)&7u];
                    bit=index&15u;
                    if(!rm.reg){
                        int32_t signed_index=index<0x8000u?(int32_t)index:(int32_t)index-65536;
                        int32_t words=(signed_index-(int32_t)bit)/16;
                        rm.offset=(uint16_t)((int32_t)rm.offset+words*2);
                    }
                }
                uint16_t value=read_operand(v,rm,true);
                uint16_t mask=(uint16_t)(1u<<bit);
                v->flags=(uint16_t)((v->flags&~CF)|((value&mask)?CF:0));
                if(kind==5u)write_operand(v,rm,true,(uint16_t)(value|mask));
                else if(kind==6u)write_operand(v,rm,true,(uint16_t)(value&~mask));
                else if(kind==7u)write_operand(v,rm,true,(uint16_t)(value^mask));
            }else if(ext==0xbc||ext==0xbd){
                // BSF/BSR: zero source sets ZF and leaves destination unchanged.
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                uint16_t value=read_operand(v,rm,true);
                if(!value)v->flags|=ZF;
                else{
                    unsigned bit=ext==0xbc?0u:15u;
                    if(ext==0xbc){while(!(value&(1u<<bit)))++bit;}
                    else{while(!(value&(1u<<bit)))--bit;}
                    v->regs[(m>>3)&7u]=(uint16_t)bit;
                    v->flags&=(uint16_t)~ZF;
                }
            }else if(ext==0xb0||ext==0xb1||ext==0xc0||ext==0xc1){
                // CMPXCHG and XADD, byte/word operands.
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                bool word=(ext&1u)!=0;
                unsigned reg=(m>>3)&7u;
                uint16_t dst=read_operand(v,rm,word);
                uint16_t src=word?v->regs[reg]:get8(v,reg);
                if(ext==0xb0||ext==0xb1){
                    uint16_t acc=word?v->regs[NOVA_AX]:get8(v,0);
                    (void)alu(v,acc,dst,word?16:8,true);
                    if(acc==dst)write_operand(v,rm,word,src);
                    else if(word)v->regs[NOVA_AX]=dst;
                    else set8(v,0,(uint8_t)dst);
                }else{
                    uint16_t sum=alu(v,dst,src,word?16:8,false);
                    // Write source first so aliased register operands retain sum.
                    if(word)v->regs[reg]=dst;
                    else set8(v,reg,(uint8_t)dst);
                    write_operand(v,rm,word,sum);
                }
            }else if(ext==0xaf){
                uint8_t m=fetch8(v);
                operand rm=decode_rm(v,m,override);
                unsigned reg=(m>>3)&7u;
                uint16_t a=v->regs[reg],b=read_operand(v,rm,true);
                int32_t lhs=a>=32768u?(int32_t)a-65536:(int32_t)a;
                int32_t rhs=b>=32768u?(int32_t)b-65536:(int32_t)b;
                int32_t product=lhs*rhs;
                v->regs[reg]=(uint16_t)product;
                v->flags&=(uint16_t)~(CF|OF);
                if(product< -32768||product>32767)v->flags|=CF|OF;
            }else goto unsupported;
            break;
        }
        case 0x90: break;
        case 0xf4: v->halted=true;return NOVA_HALTED;
        case 0x04: set8(v,0,(uint8_t)alu(v,get8(v,0),fetch8(v),8,false));break;
        case 0x05: v->regs[NOVA_AX]=alu(v,v->regs[NOVA_AX],fetch16(v),16,false);break;
        case 0x14:case 0x1c:{uint8_t x=fetch8(v);set8(v,0,(uint8_t)alu_carry(v,get8(v,0),x,8,op==0x1c,(v->flags&CF)!=0));break;}
        case 0x15:case 0x1d:{uint16_t x=fetch16(v);v->regs[NOVA_AX]=alu_carry(v,v->regs[NOVA_AX],x,16,op==0x1d,(v->flags&CF)!=0);break;}
        case 0x2c: set8(v,0,(uint8_t)alu(v,get8(v,0),fetch8(v),8,true));break;
        case 0x2d: v->regs[NOVA_AX]=alu(v,v->regs[NOVA_AX],fetch16(v),16,true);break;
        case 0x3c: (void)alu(v,get8(v,0),fetch8(v),8,true);break;
        case 0x3d: (void)alu(v,v->regs[NOVA_AX],fetch16(v),16,true);break;
        case 0xeb: {int8_t d=(int8_t)fetch8(v);v->ip=(uint16_t)(v->ip+d);break;}
        case 0xe9: {int16_t d=(int16_t)fetch16(v);v->ip=(uint16_t)(v->ip+d);break;}
        case 0xe8: {int16_t d=(int16_t)fetch16(v);push(v,v->ip);v->ip=(uint16_t)(v->ip+d);break;}
        case 0x06:push(v,v->seg[NOVA_ES]);break;
        case 0x07:v->seg[NOVA_ES]=pop(v);break;
        case 0x0e:push(v,v->seg[NOVA_CS]);break;
        case 0x16:push(v,v->seg[NOVA_SS]);break;
        case 0x17:v->seg[NOVA_SS]=pop(v);v->irq_shadow=1;break;
        case 0x1e:push(v,v->seg[NOVA_DS]);break;
        case 0x1f:v->seg[NOVA_DS]=pop(v);break;
        case 0x68:push(v,fetch16(v));break;
        case 0x6a:push(v,(uint16_t)(int16_t)(int8_t)fetch8(v));break;
        case 0x9a:{
            uint16_t target=fetch16(v),seg=fetch16(v);
            push(v,v->seg[NOVA_CS]);push(v,v->ip);
            v->seg[NOVA_CS]=seg;v->ip=target;break;
        }
        case 0xc2:case 0xca:{
            uint16_t adjust=fetch16(v);
            v->ip=pop(v);if(op==0xca)v->seg[NOVA_CS]=pop(v);
            v->regs[NOVA_SP]=(uint16_t)(v->regs[NOVA_SP]+adjust);break;
        }
        case 0xcb:v->ip=pop(v);v->seg[NOVA_CS]=pop(v);break;
        case 0xc3: v->ip=pop(v);break;
        // Read-only virtual VGA status and DAC write-index registers.
        // No guest port access is forwarded to the host.
        case 0xe4: case 0xec:{
            uint16_t port=op==0xe4?fetch8(v):v->regs[NOVA_DX];
            uint8_t value;
            if(port==0x21)value=v->pic_mask;
            else if(port==0x20)value=(uint8_t)(v->pic_read_isr?v->timer_in_service:v->timer_pending);
            else if(port==0x3c8)value=v->dac_index;
            else if(port==0x3c7)value=v->dac_read_mode?3u:0u;
            else if(port==0x3c9){
                value=(uint8_t)(v->palette[(unsigned)v->dac_read_index*3u+v->dac_read_component]>>2);
                if(++v->dac_read_component==3){v->dac_read_component=0;v->dac_read_index++;}
            }
            else if(port==0x3da){
                // Deterministic synthetic retrace driven by executed instructions.
                // A complete cycle is 256 instructions; the last 32 are retrace.
                unsigned phase=(unsigned)(v->instructions&255u);
                value=(uint8_t)(phase>=224u?9u:0u);
            }else {v->ip=start;return NOVA_IO_FAULT;}
            set8(v,0,value);break;
        }
        case 0xe6: case 0xee: {uint16_t port=op==0xe6?fetch8(v):v->regs[NOVA_DX];enum nova_result r=output(v,port,get8(v,0));if(r!=NOVA_BUDGET){v->ip=start;return r;}break;}
        default: unsupported: v->fault_opcode=op;v->ip=start;return NOVA_UNSUPPORTED;
        }
    }
    return NOVA_BUDGET;
}




