#ifndef PLATFORM_MEM_H_
#define PLATFORM_MEM_H_

#include <stdint.h>

/*
 * Виміряна глибина стека (stack painting), методичка ЛР3, §5.4.
 *
 * На старті область зарезервованого стека (_estack - _Min_Stack_Size .. поточний SP)
 * заповнюється шаблоном; пізніше знаходиться найнижча адреса, де шаблон зіпсовано.
 * Якщо використано весь резерв — стек, найімовірніше, вийшов за його межі.
 */

void platform_stack_paint(void);              /* першим рядком main() */
uint32_t platform_stack_used_bytes(void);     /* максимальна глибина з моменту фарбування */
uint32_t platform_stack_reserved_bytes(void); /* _Min_Stack_Size з лінкер-скрипта */

/*
 * Heap newlib (методичка ЛР3, §5.4). malloc у прошивку підтягує бібліотека
 * (newlib-nano), а не наш код. Межа heap береться через _sbrk(0): heap лише
 * зростає (як правило, не зменшується — методичка, §5.4), тож це і є пік.
 */
uint32_t platform_heap_used_bytes(void);     /* _sbrk(0) - _end */
uint32_t platform_heap_reserved_bytes(void); /* _Min_Heap_Size з лінкер-скрипта */

#endif /* PLATFORM_MEM_H_ */