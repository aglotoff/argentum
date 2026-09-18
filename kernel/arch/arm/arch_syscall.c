#include <kernel/process.h>
#include <kernel/sys.h>
#include <kernel/vmspace.h>

// Extract the system call number from the SVC instruction opcode
int
sys_arch_get_num(struct Thread *my_thread)
{
  int *pc = (int *) (my_thread->tf->pc - 4);
  // FIXME: use safe copy functions
  return *pc & 0xFFFFFF;
}

// Get the n-th argument from the current process' trap frame.
// Support up to 6 system call arguments
int32_t
sys_arch_get_arg(struct Thread *my_thread, int n)
{
  switch (n) {
  case 0:
    return my_thread->tf->r0;
  case 1:
    return my_thread->tf->r1;
  case 2:
    return my_thread->tf->r2;
  case 3:
    return my_thread->tf->r3;
  case 4:
    return my_thread->tf->r4;
  case 5:
    return my_thread->tf->r5;
  default:
    k_panic("Invalid argument number: %d", n);
    return 0;
  }
}
