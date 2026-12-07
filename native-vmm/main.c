#include "nova_vmm.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <inttypes.h>

int main(int argc,char **argv){
    if(argc!=2 && argc!=3){fprintf(stderr,"Usage: %s disk-image.bin [instruction-budget]\n",argv[0]);return 2;}
    uint64_t budget=100000;
    if(argc==3){
        char *end=NULL;errno=0;unsigned long long value=strtoull(argv[2],&end,10);
        if(errno||end==argv[2]||*end||value==0||value>10000000){fputs("Budget must be 1..10000000\n",stderr);return 2;}
        budget=(uint64_t)value;
    }
    FILE *input=fopen(argv[1],"rb");if(!input){perror("boot sector");return 2;}
    uint8_t *image=malloc(NOVA_MAX_DISK_SIZE);if(!image){fclose(input);perror("image allocation");return 2;}
    size_t len=fread(image,1,NOVA_MAX_DISK_SIZE,input);
    int excess=fgetc(input);bool failed=ferror(input)!=0;fclose(input);
    if(failed||len<512||len%512||excess!=EOF){fputs("Expected a sector-aligned image of 512 bytes to 16 MiB\n",stderr);free(image);return 2;}
    nova_vm *vm=calloc(1,sizeof(*vm));if(!vm){perror("VM allocation");free(image);return 2;}
    if(!nova_load_disk_image(vm,image,len)){fputs("Invalid disk image or boot signature\n",stderr);free(vm);free(image);return 2;}
    enum nova_result result=nova_run(vm,budget);
    for(size_t i=0;i<vm->output_len;i++){
        unsigned c=vm->output[i];if(c>=32&&c<=126)putchar((int)c);else printf("\\x%02x",c);
    }
    printf("\nResult=%d instructions=%" PRIu64 " CS:IP=%04x:%04x fault=%02x\n",(int)result,vm->instructions,(unsigned)vm->seg[NOVA_CS],(unsigned)vm->ip,(unsigned)vm->fault_opcode);
    free(vm);free(image);return result==NOVA_HALTED?0:1;
}
