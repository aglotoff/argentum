#include <kernel/process.h>
#include <kernel/sys.h>
#include <kernel/vmspace.h>

int
sys_arch_get_num(struct Thread *my_thread)
{
  return my_thread->tf->eax;
}

int32_t
sys_arch_get_arg(struct Thread *my_thread, int n)
{
  switch (n) {
  case 0:
    return my_thread->tf->edx;
  case 1:
    return my_thread->tf->ecx;
  case 2:
    return my_thread->tf->ebx;
  case 3:
    return my_thread->tf->edi;
  case 4:
    return my_thread->tf->esi;
  case 5:
    k_panic("not implemented");
    // fall through
  default:
    return -1;
  }
}
