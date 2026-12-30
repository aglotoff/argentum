#include <kernel/core/config.h>
#include <kernel/core/spinlock.h>

// ARMv7-specific code to acquire a spinlock
void
k_arch_spinlock_acquire(volatile int *locked)
{
  int status, one;

  asm volatile(
    "\tmov     %1, #1\n"           // Load the "lock acquired" value
    "\t1:\n"
    "\tldrex   %0, [%2]\n"         // Read the lock field
    "\tcmp     %0, #0\n"           // Is the lock free?
    "\tbeq     2f\n"               // Yes - try to acquire it
    "\twfe\n"                      // No - wait for a release event
    "\tb       1b\n"
    "\t2:\n"
    "\tstrex   %0, %1, [%2]\n"     // Try and acquire the lock
    "\tcmp     %0, #0\n"           // Did this succeed?
    "\tbne     1b\n"               // No - try again
    "\tdmb     ish\n"              // Acquire barrier
    : "=&r"(status), "=&r"(one)
    : "r"(locked)
    : "memory", "cc");
}

// ARMv7-specific code to release a spinlock
void
k_arch_spinlock_release(volatile int *locked)
{
  int zero;

  asm volatile(
    "\tdmb     ishst\n"            // Release barrier
    "\tmov     %0, #0\n"
    "\tstr     %0, [%1]\n"
    "\tdsb     ish\n"              // Ensure store is visible before wakeup
    "\tsev\n"                      // Wake spinning CPUs
    : "=&r"(zero)
    : "r"(locked)
    : "memory");
}
