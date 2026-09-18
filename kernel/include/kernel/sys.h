#ifndef __KERNEL_INCLUDE_KERNEL_SYSCALL_H__
#define __KERNEL_INCLUDE_KERNEL_SYSCALL_H__

#ifndef __ARGENTUM_KERNEL__
#error "This is a kernel header; user programs should not #include it"
#endif

#include <stdint.h>
#include <arch/syscall.h>

struct Thread;

typedef int32_t sys_ret_t;

#ifndef SYS_ARCH_GET_NUM_DEFINED 
int     sys_arch_get_num(struct Thread *);
#endif

#ifndef SYS_ARCH_GET_ARG_DEFINED 
int32_t sys_arch_get_arg(struct Thread *, int);
#endif

sys_ret_t sys_dispatch(struct Thread *);

sys_ret_t sys_exit(struct Thread *);
sys_ret_t sys_getpid(struct Thread *);
sys_ret_t sys_getppid(struct Thread *);
sys_ret_t sys_clock_time(struct Thread *);
sys_ret_t sys_fork(struct Thread *);
sys_ret_t sys_wait(struct Thread *);
sys_ret_t sys_exec(struct Thread *);
sys_ret_t sys_open(struct Thread *);
sys_ret_t sys_fcntl(struct Thread *);
sys_ret_t sys_umask(struct Thread *);
sys_ret_t sys_chdir(struct Thread *);
sys_ret_t sys_fchdir(struct Thread *);
sys_ret_t sys_link(struct Thread *);
sys_ret_t sys_unlink(struct Thread *);
sys_ret_t sys_rmdir(struct Thread *);
sys_ret_t sys_close(struct Thread *);
sys_ret_t sys_sbrk(struct Thread *);
sys_ret_t sys_mknod(struct Thread *);
sys_ret_t sys_uname(struct Thread *);
sys_ret_t sys_chmod(struct Thread *);
sys_ret_t sys_socket(struct Thread *);
sys_ret_t sys_bind(struct Thread *);
sys_ret_t sys_connect(struct Thread *);
sys_ret_t sys_listen(struct Thread *);
sys_ret_t sys_accept(struct Thread *);
sys_ret_t sys_test(struct Thread *);
sys_ret_t sys_sigaction(struct Thread *);
sys_ret_t sys_sigreturn(struct Thread *);
sys_ret_t sys_nanosleep(struct Thread *);
sys_ret_t sys_recvfrom(struct Thread *);
sys_ret_t sys_sendto(struct Thread *);
sys_ret_t sys_setsockopt(struct Thread *);
sys_ret_t sys_getuid(struct Thread *);
sys_ret_t sys_geteuid(struct Thread *);
sys_ret_t sys_getgid(struct Thread *);
sys_ret_t sys_getegid(struct Thread *);
sys_ret_t sys_getpgid(struct Thread *);
sys_ret_t sys_setpgid(struct Thread *);
sys_ret_t sys_access(struct Thread *);
sys_ret_t sys_pipe(struct Thread *);
sys_ret_t sys_mmap(struct Thread *);
sys_ret_t sys_select(struct Thread *);
sys_ret_t sys_sigpending(struct Thread *);
sys_ret_t sys_sigprocmask(struct Thread *);
sys_ret_t sys_sigsuspend(struct Thread *);
sys_ret_t sys_kill(struct Thread *);
sys_ret_t sys_readlink(struct Thread *);
sys_ret_t sys_times(struct Thread *);
sys_ret_t sys_mount(struct Thread *);
sys_ret_t sys_gethostbyname(struct Thread *);
sys_ret_t sys_setitimer(struct Thread *);
sys_ret_t sys_rename(struct Thread *);
sys_ret_t sys_chown(struct Thread *);
sys_ret_t sys_utime(struct Thread *);
sys_ret_t sys_symlink(struct Thread *);
sys_ret_t sys_ipc_send(struct Thread *);
sys_ret_t sys_ipc_sendv(struct Thread *);

#endif  // !__KERNEL_INCLUDE_KERNEL_SYSCALL_H__
