#ifndef _ARCH_I386_ARCH_CORE_H
#define _ARCH_I386_ARCH_CORE_H

#include <stdint.h>

static inline uint32_t
k_arch_eflags_get(void)
{
  uint32_t eflags;

  asm volatile("pushfl; popl %0" : "=r" (eflags));
  return eflags;
}

#define K_ARCH_EFLAGS_IF         (1 << 9)    // Interrupt enable

static inline int
k_arch_irq_is_enabled(void) 
{
  return k_arch_eflags_get() & K_ARCH_EFLAGS_IF;
}

#define K_ARCH_IRQ_IS_ENABLED_DEFINED 1

static inline void
k_arch_irq_enable(void)
{
  asm volatile("sti" : : : "memory");
}

#define K_ARCH_IRQ_ENABLE_DEFINED

static inline void
k_arch_irq_disable(void)
{
  asm volatile("cli" : : : "memory");
}

#define K_ARCH_IRQ_DISABLE_DEFINED

static inline int
k_arch_irq_state_save(void)
{
  uint32_t eflags = k_arch_eflags_get();

  asm volatile("cli" : : : "memory");
  return eflags & K_ARCH_EFLAGS_IF;
}

#define K_ARCH_IRQ_STATE_SAVE_DEFINED

static inline void
k_arch_irq_state_restore(int status)
{
  if (status & K_ARCH_EFLAGS_IF)
    asm volatile("sti" : : : "memory");
  else
    asm volatile("cli" : : : "memory");
}

#define K_ARCH_IRQ_STATE_RESTORE_DEFINED

extern unsigned lapic_id(void);

static inline unsigned
k_cpu_id(void)
{
  return lapic_id();
}

#define K_CPU_ID_DEFINED

static inline int
k_arch_xchg(volatile int *p, int new_value)
{
	int old_value;

	asm volatile("lock\n\t"
               "xchgl %0, %1" :
			         "+m" (*p), "=a" (old_value) :
		           "1" (new_value) :
			         "cc", "memory");
	return old_value;
}

static inline void
k_arch_spinlock_acquire(volatile int *locked)
{
  while (k_arch_xchg(locked, 1) != 0)
    ;
}

#define K_ARCH_SPINLOCK_ACQUIRE_DEFINED

static inline void
k_arch_spinlock_release(volatile int *locked)
{
  k_arch_xchg(locked, 0);
}

#define K_ARCH_SPINLOCK_RELEASE_DEFINED

#endif // !_ARCH_I386_ARCH_CORE_H
