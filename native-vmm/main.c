#define _POSIX_C_SOURCE 200809L
#include "nova_vmm.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <inttypes.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/file.h>

// Line-oriented control protocol for a local, parent-owned VM process.
// Guest-controlled bytes are emitted only as hexadecimal, never as raw commands.
static void hex_bytes(const uint8_t *bytes,size_t len){
    for(size_t i=0;i<len;i++)printf("%02x",(unsigned)bytes[i]);
}
static bool number(const char *arg,unsigned base,uint64_t max,uint64_t *out){
    if(!*arg||*arg<'0'||*arg>'9')return false;
    char *end=NULL;errno=0;unsigned long long n=strtoull(arg,&end,(int)base);
    if(errno||*end||n>max)return false;
    *out=(uint64_t)n;return true;
}
// Only the explicitly opened private disk is writable. Never accept a path from a guest.
static bool flush_disk(nova_vm *vm,int fd){
    if(fd<0)return false;
    struct stat st;
    // Refuse to extend a disk that was truncated or resized outside the VM.
    if(fstat(fd,&st)<0||!S_ISREG(st.st_mode)||st.st_nlink!=1||st.st_size!=(off_t)vm->disk_len)return false;
    bool dirty=false;
    size_t sectors=vm->disk_len/NOVA_DISK_SECTOR_SIZE;
    for(size_t i=0;i<sectors;i++){
        if(!nova_disk_sector_dirty(vm,i))continue;
        dirty=true;
        size_t sent=0;const uint8_t *data=vm->disk+i*NOVA_DISK_SECTOR_SIZE;
        while(sent<NOVA_DISK_SECTOR_SIZE){
            ssize_t n=pwrite(fd,data+sent,NOVA_DISK_SECTOR_SIZE-sent,(off_t)(i*NOVA_DISK_SECTOR_SIZE+sent));
            if(n<0&&errno==EINTR)continue;
            if(n<=0)return false;
            sent+=(size_t)n;
        }
    }
    if(dirty){
        int rc;
        do { rc=fsync(fd); } while(rc<0&&errno==EINTR);
        if(rc!=0)return false;
    }
    if(dirty)memset(vm->disk_dirty,0,sizeof(vm->disk_dirty));
    return true;
}
static int console_loop(nova_vm *vm,int persistent_fd){
    char line[128];puts("NOVA-CONSOLE 1");fflush(stdout);
    for(;;){
        size_t n=0;bool invalid=false;int ch;
        while((ch=getchar())!=EOF&&ch!='\n'){
            if(ch==0||n>=sizeof(line)-1)invalid=true;
            else line[n++]=(char)ch;
        }
        if(ch==EOF){
            if(n||invalid){puts("ERROR command-length");fflush(stdout);}
            break;
        }
        if(invalid){puts("ERROR command-length");fflush(stdout);continue;}
        line[n]=0;if(n&&line[n-1]=='\r')line[--n]=0;
        uint64_t value=0;
        if(!strcmp(line,"quit")){if(persistent_fd>=0&&!flush_disk(vm,persistent_fd)){puts("ERROR disk-flush");fflush(stdout);return 2;}puts("OK quit");fflush(stdout);return 0;}
        if(!strcmp(line,"screen")){
            if(vm->video_mode==0x13&&vm->instructions!=0){
                nova_graphics_screen graphics;
                if(!nova_console_graphics_snapshot(vm,&graphics))puts("ERROR video-mode");
                else {
                    printf("GRAPHICS %u %u ",NOVA_GRAPHICS_WIDTH,NOVA_GRAPHICS_HEIGHT);
                    hex_bytes(graphics.palette,sizeof(graphics.palette));putchar(' ');
                    hex_bytes(graphics.pixels,sizeof(graphics.pixels));putchar('\n');
                }
                fflush(stdout);if(ferror(stdout))return 2;continue;
            }
            nova_text_screen screen;
            if(vm->instructions==0)nova_console_boot_snapshot(&screen);
            else nova_console_snapshot(vm,&screen);
            printf("SCREEN %u %u ",(unsigned)screen.cursor_row,(unsigned)screen.cursor_col);
            hex_bytes(screen.cells,sizeof(screen.cells));putchar('\n');
        }else if(!strcmp(line,"drain")){
            printf("OUTPUT %zu ",vm->output_len);hex_bytes(vm->output,vm->output_len);
            putchar('\n');vm->output_len=0;
        }else if(!strcmp(line,"disk-flush")){
            if(persistent_fd<0)puts("ERROR disk-not-persistent");
            else if(flush_disk(vm,persistent_fd))puts("OK disk-flush");
            else {puts("ERROR disk-flush");fflush(stdout);return 2;}
        }else if(!strcmp(line,"disk-info")){
            printf("DISK %zu %s\n",vm->disk_len/NOVA_DISK_SECTOR_SIZE,vm->disk_writable?"rw":"ro");
        }else if(!strcmp(line,"disk-dirty")){
            size_t sectors=vm->disk_len/NOVA_DISK_SECTOR_SIZE;
            printf("DIRTY %zu ",sectors);hex_bytes(vm->disk_dirty,(sectors+7u)/8u);putchar('\n');
        }else if(!strncmp(line,"disk-sector ",12)&&number(line+12,10,NOVA_MAX_DISK_SIZE/NOVA_DISK_SECTOR_SIZE-1u,&value)){
            uint8_t sector[NOVA_DISK_SECTOR_SIZE];
            if(!nova_disk_read_sector(vm,(size_t)value,sector))puts("ERROR disk-range");
            else {printf("SECTOR %" PRIu64 " ",value);hex_bytes(sector,sizeof(sector));putchar('\n');}
        }else if(!strcmp(line,"clock-external")){
            vm->external_clock=true;
            puts("OK clock-external");
        }else if(!strncmp(line,"clock-tick ",11)&&number(line+11,10,UINT32_MAX,&value)){
            if(!vm->external_clock)puts("ERROR clock-mode");
            else {nova_timer_advance(vm,(uint32_t)value);printf("CLOCK %" PRIu64 "\n",vm->clock_ticks);}
        }else if(!strncmp(line,"run ",4)&&number(line+4,10,10000000,&value)&&value){
            enum nova_result result=nova_run(vm,value);
            if(persistent_fd>=0&&!flush_disk(vm,persistent_fd)){puts("ERROR disk-flush");fflush(stdout);return 2;}
            printf("STATE %d %" PRIu64 " %04x:%04x %02x\n",(int)result,vm->instructions,
                (unsigned)vm->seg[NOVA_CS],(unsigned)vm->ip,(unsigned)vm->fault_opcode);
        }else if(!strncmp(line,"pointer ",8)){
            uint64_t x,y,buttons;char *a=line+8,*b=strchr(a,' '),*c=b?strchr(b+1,' '):NULL;
            if(!b||!c)puts("ERROR pointer");
            else{
                *b++=0;*c++=0;
                if(!number(a,10,65535,&x)||!number(b,10,65535,&y)||!number(c,10,7,&buttons)||
                   !nova_console_pointer(vm,(unsigned)x,(unsigned)y,(unsigned)buttons))puts("ERROR pointer");
                else puts("OK pointer");
            }
        }else if(!strncmp(line,"key ",4)&&number(line+4,0,65535,&value)&&value){
            puts(nova_console_key(vm,(uint16_t)value)?"OK key":"ERROR queue-full");
        }else puts("ERROR command");
        fflush(stdout);
        if(ferror(stdout))return 2;
    }
    if(persistent_fd>=0&&!flush_disk(vm,persistent_fd))return 2;
    return ferror(stdin)?2:0;
}
int main(int argc,char **argv){
    bool persistent=argc==3&&!strcmp(argv[1],"--console-persistent");
    bool writable=persistent||(argc==3&&!strcmp(argv[1],"--console-rw"));
    bool console=writable||(argc==3&&!strcmp(argv[1],"--console"));
    if(argc!=2 && argc!=3){fprintf(stderr,"Usage: %s disk-image.bin [instruction-budget] | --console[-rw|-persistent] disk-image.bin\n",argv[0]);return 2;}
    uint64_t budget=100000;
    if(argc==3&&!console){
        char *end=NULL;errno=0;unsigned long long value=strtoull(argv[2],&end,10);
        if(errno||end==argv[2]||*end||value==0||value>10000000){fputs("Budget must be 1..10000000\n",stderr);return 2;}
        budget=(uint64_t)value;
    }
    FILE *input=NULL;int disk_fd=-1;
    if(persistent){
        disk_fd=open(argv[2],O_RDWR|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
        struct stat st;
        if(disk_fd<0||fstat(disk_fd,&st)<0||!S_ISREG(st.st_mode)||st.st_nlink!=1||flock(disk_fd,LOCK_EX|LOCK_NB)<0){
            fputs("Cannot open exclusive private disk\n",stderr);if(disk_fd>=0)close(disk_fd);return 2;
        }
        input=fdopen(disk_fd,"r+b");if(!input){close(disk_fd);perror("private disk");return 2;}
    }else {
        int fd=open(argv[console?2:1],O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
        struct stat st;
        if(fd<0||fstat(fd,&st)<0||!S_ISREG(st.st_mode)||flock(fd,LOCK_SH|LOCK_NB)<0){
            fputs("Cannot open shared regular disk image\n",stderr);
            if(fd>=0)close(fd);
            return 2;
        }
        input=fdopen(fd,"rb");
        if(!input){close(fd);perror("disk image");return 2;}
    }
    if(!input){perror("boot sector");return 2;}
    if(fseek(input,0,SEEK_END)!=0){perror("image seek");fclose(input);return 2;}
    long size=ftell(input);
    if(size<512 || size>NOVA_MAX_DISK_SIZE || size%512 || fseek(input,0,SEEK_SET)!=0){
        fputs("Expected a sector-aligned image of 512 bytes to 16 MiB\n",stderr);fclose(input);return 2;
    }
    size_t len=(size_t)size;
    uint8_t *image=malloc(len);
    if(!image){perror("image allocation");fclose(input);return 2;}
    size_t got=fread(image,1,len,input);int extra=fgetc(input);
    bool failed=ferror(input)!=0;if(!persistent)fclose(input);
    if(failed||got!=len||extra!=EOF){fputs("Image changed or read failed\n",stderr);if(persistent)fclose(input);free(image);return 2;}
    nova_vm *vm=calloc(1,sizeof(*vm));if(!vm){perror("VM allocation");if(persistent)fclose(input);free(image);return 2;}
    if(!(writable?nova_load_writable_disk_image(vm,image,len):nova_load_disk_image(vm,image,len))){fputs("Invalid boot signature\n",stderr);if(persistent)fclose(input);free(image);free(vm);return 2;}
    if(console){int status=console_loop(vm,disk_fd);if(persistent&&fclose(input)!=0)status=2;free(vm);free(image);return status;}
    enum nova_result result=nova_run(vm,budget);
    for(size_t i=0;i<vm->output_len;i++){
        unsigned c=vm->output[i];if(c>=32&&c<=126)putchar((int)c);else printf("\\x%02x",c);
    }
    printf("\nResult=%d instructions=%" PRIu64 " CS:IP=%04x:%04x fault=%02x\n",(int)result,vm->instructions,(unsigned)vm->seg[NOVA_CS],(unsigned)vm->ip,(unsigned)vm->fault_opcode);
    free(vm);free(image);return result==NOVA_HALTED?0:1;
}
