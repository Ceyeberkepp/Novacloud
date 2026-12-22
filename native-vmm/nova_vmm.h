#ifndef NOVA_VMM_H
#define NOVA_VMM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOVA_RAM_SIZE (1u << 20)
#define NOVA_BOOT_ADDRESS 0x7c00u
#define NOVA_OUTPUT_SIZE 4096u
#define NOVA_TEXT_COLS 80u
#define NOVA_TEXT_ROWS 25u
#define NOVA_TEXT_BYTES (NOVA_TEXT_COLS * NOVA_TEXT_ROWS * 2u)
#define NOVA_TEXT_ADDRESS 0xb8000u
#define NOVA_GRAPHICS_WIDTH 320u
#define NOVA_GRAPHICS_HEIGHT 200u
#define NOVA_GRAPHICS_BYTES (NOVA_GRAPHICS_WIDTH * NOVA_GRAPHICS_HEIGHT)
#define NOVA_GRAPHICS_ADDRESS 0xa0000u
#define NOVA_PALETTE_BYTES (256u * 3u)
#define NOVA_KEY_CAPACITY 32u
#define NOVA_MAX_DISK_SIZE (16u * 1024u * 1024u)
#define NOVA_DISK_SECTOR_SIZE 512u
#define NOVA_DISK_DIRTY_BYTES (NOVA_MAX_DISK_SIZE / NOVA_DISK_SECTOR_SIZE / 8u)
enum nova_reg { NOVA_AX, NOVA_CX, NOVA_DX, NOVA_BX, NOVA_SP, NOVA_BP, NOVA_SI, NOVA_DI };
enum nova_segment { NOVA_ES, NOVA_CS, NOVA_SS, NOVA_DS };
enum nova_result { NOVA_HALTED, NOVA_BUDGET, NOVA_UNSUPPORTED, NOVA_IO_FAULT, NOVA_OUTPUT_FULL, NOVA_WAIT_INPUT };
typedef struct {
    uint8_t ram[NOVA_RAM_SIZE];
    uint16_t regs[8], seg[4], ip, flags;
    uint8_t output[NOVA_OUTPUT_SIZE];
    size_t output_len;
    uint64_t instructions;
    uint8_t pic_mask, irq_shadow;
    bool timer_pending, timer_in_service, pic_read_isr;
    bool external_clock;
    uint64_t clock_ticks, clock_base_instruction_tick, clock_last_read_day;
    uint32_t clock_base_day_tick;
    uint8_t fault_opcode;
    bool halted;
    uint8_t cursor_row, cursor_col, cursor_start, cursor_end;
    uint8_t video_mode, dac_index, dac_component;
    uint8_t dac_read_index, dac_read_component;
    bool dac_read_mode;
    uint8_t palette[NOVA_PALETTE_BYTES];
    uint16_t mouse_x,mouse_y,mouse_min_x,mouse_max_x,mouse_min_y,mouse_max_y;
    uint8_t mouse_buttons;
    uint16_t keys[NOVA_KEY_CAPACITY];
    size_t key_head, key_count;
    // Borrowed image; caller must keep separate storage alive until reset.
    // Writable mode requires private, exclusively owned memory. Never a host device.
    const uint8_t *disk;
    size_t disk_len;
    uint8_t *disk_writable;
    uint8_t disk_dirty[NOVA_DISK_DIRTY_BYTES];
} nova_vm;

// Host-side console API; serialize calls with nova_run. Cells alternate glyph/attribute.
typedef struct {
    uint8_t cells[NOVA_TEXT_BYTES];
    uint8_t cursor_row, cursor_col;
} nova_text_screen;
// Original firmware presentation, separate from guest video RAM.
void nova_console_boot_snapshot(nova_text_screen *screen);
void nova_console_snapshot(const nova_vm *vm, nova_text_screen *screen);
typedef struct {
    uint8_t pixels[NOVA_GRAPHICS_BYTES];
    uint8_t palette[NOVA_PALETTE_BYTES];
} nova_graphics_screen;
bool nova_console_graphics_snapshot(const nova_vm *vm, nova_graphics_screen *screen);
bool nova_console_key(nova_vm *vm, uint16_t bios_key);
// Host pointer coordinates are normalized to 0..65535, button mask left/right/middle.
bool nova_console_pointer(nova_vm *vm, unsigned x, unsigned y, unsigned buttons);
void nova_reset(nova_vm *vm);
bool nova_load_boot_sector(nova_vm *vm, const uint8_t *sector, size_t len);
bool nova_load_disk_image(nova_vm *vm, const uint8_t *image, size_t len);
// Explicit opt-in; guest writes update only this caller-owned private image.
bool nova_load_writable_disk_image(nova_vm *vm, uint8_t *image, size_t len);
bool nova_disk_sector_dirty(const nova_vm *vm, size_t lba);
bool nova_disk_read_sector(const nova_vm *vm, size_t lba, uint8_t out[NOVA_DISK_SECTOR_SIZE]);
// Advance synthetic BIOS ticks, including while halted. Serialize with nova_run.
// Set external_clock=true before execution to disable instruction-derived ticks.
// In external mode the caller supplies all elapsed ticks, including while halted.
void nova_timer_advance(nova_vm *vm, uint32_t ticks);
enum nova_result nova_run(nova_vm *vm, uint64_t budget);
uint8_t nova_read8(const nova_vm *vm, uint16_t segment, uint16_t offset);
void nova_write8(nova_vm *vm, uint16_t segment, uint16_t offset, uint8_t value);
#endif

