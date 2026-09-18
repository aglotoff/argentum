#ifndef __KERNEL_INCLUDE_KERNEL_TRAP_H__
#define __KERNEL_INCLUDE_KERNEL_TRAP_H__

#include <arch/trap.h>

struct Thread;

int  arch_trap_frame_init(struct Thread *, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
void arch_trap_frame_pop(struct TrapFrame *);
int  arch_trap_is_user(struct TrapFrame *);

int timer_irq(int, void *, struct Thread *);
int ipi_irq(int, void *, struct Thread *);

#endif  // __KERNEL_INCLUDE_KERNEL_TRAP_H__
