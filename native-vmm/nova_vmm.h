#ifndef NOVA_VMM_H
#define NOVA_VMM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOVA_RAM_SIZE (1u << 20)
#define NOVA_BOOT_ADDRESS 0x7c00u
#define NOVA_OUTPUT_SIZE 4096u
enum nova_reg { NOVA_AX, NOVA_CX, NOVA_DX, NOVA_BX, NOVA_SP, NOVA_BP, NOVA_SI, NOVA_DI };
enum nova_segment { NOVA_ES, NOVA_CS, NOVA_SS, NOVA_DS };
enum nova_result { NOVA_HALTED, NOVA_BUDGET, NOVA_UNSUPPORTED, NOVA_IO_FAULT, NOVA_OUTPUT_FULL };
typedef struct {
    uint8_t ram[NOVA_RAM_SIZE];
    uint16_t regs[8], seg[4], ip, flags;
    uint8_t output[NOVA_OUTPUT_SIZE];
    size_t output_len;
    uint64_t instructions;
    uint8_t fault_opcode;
    bool halted;
} nova_vm;

void nova_reset(nova_vm *vm);
bool nova_load_boot_sector(nova_vm *vm, const uint8_t *sector, size_t len);
enum nova_result nova_run(nova_vm *vm, uint64_t budget);
uint8_t nova_read8(const nova_vm *vm, uint16_t segment, uint16_t offset);
void nova_write8(nova_vm *vm, uint16_t segment, uint16_t offset, uint8_t value);
#endif
