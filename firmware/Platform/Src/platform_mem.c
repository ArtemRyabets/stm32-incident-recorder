#include "platform_mem.h"
#include "stm32c0xx_hal.h"
#include <stddef.h>

extern uint8_t  _estack;
extern uint32_t _Min_Stack_Size;
extern uint32_t _Min_Heap_Size;
extern uint8_t  _end;

void *_sbrk(ptrdiff_t incr);

#define STACK_PATTERN    0xDEADBEEFU
#define STACK_SAFE_WORDS 16U

static uint32_t *stack_bottom(void) {
    return (uint32_t *)((uint32_t)&_estack - (uint32_t)&_Min_Stack_Size);
}

void platform_stack_paint(void) {
    uint32_t *p = stack_bottom();
    uint32_t *sp = (uint32_t *)__get_MSP();
    while (p < (sp - STACK_SAFE_WORDS)) {
        *p++ = STACK_PATTERN;
    }
}

uint32_t platform_stack_used_bytes(void) {
    uint32_t *p = stack_bottom();
    uint32_t *top = (uint32_t *)&_estack;
    while ((p < top) && (*p == STACK_PATTERN)) {
        p++;
    }
    return (uint32_t)&_estack - (uint32_t)p;
}

uint32_t platform_stack_reserved_bytes(void) { return (uint32_t)&_Min_Stack_Size; }
uint32_t platform_heap_used_bytes(void) { return (uint32_t)((uint8_t *)_sbrk(0) - &_end); }
uint32_t platform_heap_reserved_bytes(void) { return (uint32_t)&_Min_Heap_Size; }
