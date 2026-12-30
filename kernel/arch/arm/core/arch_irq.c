#include <kernel/core/config.h>
#include <kernel/core/irq.h>

#define PSR_I           (1 << 7)      // Interrupt disable bit

static inline k_uint32_t
cpsr_get(void)
{
  k_uint32_t val;

  asm volatile("mrs %0, cpsr" : "=r" (val));
  return val;
}

int
k_arch_irq_is_enabled(void)
{
  return (cpsr_get() & PSR_I) == 0;
}

void
k_arch_irq_enable(void)
{
  asm volatile("cpsie i" : : : "memory");
}

void
k_arch_irq_disable(void)
{
  asm volatile("cpsid i" : : : "memory");
}

int
k_arch_irq_state_save(void)
{
  k_uint32_t cpsr;

  asm volatile("mrs %0, cpsr\n\t"
               "cpsid i"
               : "=r" (cpsr)
               :
               : "memory");
  return (cpsr & PSR_I) == 0;
}

void
k_arch_irq_state_restore(int status)
{
  if (status)
    asm volatile("cpsie i" : : : "memory");
  else
    asm volatile("cpsid i" : : : "memory");
}
