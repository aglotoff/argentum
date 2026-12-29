#include <kernel/core/assert.h>
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/utsname.h>
#include <netdb.h>
#include <time.h>

#include <kernel/console.h>
#include <kernel/core/config.h>
#include <kernel/fd.h>
#include <kernel/ipc.h>
#include <kernel/fs/fs.h>
#include <kernel/vmspace.h>
#include <kernel/net.h>
#include <kernel/pipe.h>
#include <kernel/process.h>
#include <kernel/sys.h>
#include <kernel/types.h>
#include <kernel/object_pool.h>
#include <kernel/core/irq.h>
#include <kernel/time.h>
#include <kernel/signal.h>
#include <kernel/monitor.h>

#include <lwip/sockets.h>

static int32_t (*syscalls[])(struct Thread *) = {
  [__SYS_FORK]          = sys_fork,
  [__SYS_EXEC]          = sys_exec,
  [__SYS_WAIT]          = sys_wait,
  [__SYS_EXIT]          = sys_exit,
  [__SYS_GETPID]        = sys_getpid,
  [__SYS_GETPPID]       = sys_getppid,
  [__SYS_CHDIR]         = sys_chdir,
  [__SYS_FCHDIR]        = sys_fchdir,
  [__SYS_OPEN]          = sys_open,
  [__SYS_FCNTL]         = sys_fcntl,
  [__SYS_UMASK]         = sys_umask,
  [__SYS_MKNOD]         = sys_mknod,
  [__SYS_LINK]          = sys_link,
  [__SYS_UNLINK]        = sys_unlink,
  [__SYS_RMDIR]         = sys_rmdir,
  [__SYS_CLOSE]         = sys_close,
  [__SYS_SBRK]          = sys_sbrk,
  [__SYS_UNAME]         = sys_uname,
  [__SYS_CHMOD]         = sys_chmod,
  [__SYS_CLOCK_TIME]    = sys_clock_time,
  [__SYS_SOCKET]        = sys_socket,
  [__SYS_BIND]          = sys_bind,
  [__SYS_LISTEN]        = sys_listen,
  [__SYS_ACCEPT]        = sys_accept,
  [__SYS_CONNECT]       = sys_connect,
  [__SYS_TEST]          = sys_test,
  [__SYS_SIGACTION]     = sys_sigaction,
  [__SYS_SIGRETURN]     = sys_sigreturn,
  [__SYS_SIGPENDING]    = sys_sigpending,
  [__SYS_SIGPROCMASK]   = sys_sigprocmask,
  [__SYS_NANOSLEEP]     = sys_nanosleep,
  [__SYS_RECVFROM]      = sys_recvfrom,
  [__SYS_SENDTO]        = sys_sendto,
  [__SYS_SETSOCKOPT]    = sys_setsockopt,
  [__SYS_GETUID]        = sys_getuid,
  [__SYS_GETEUID]       = sys_geteuid,
  [__SYS_GETGID]        = sys_getgid,
  [__SYS_GETEGID]       = sys_getegid,
  [__SYS_GETPGID]       = sys_getpgid,
  [__SYS_SETPGID]       = sys_setpgid,
  [__SYS_ACCESS]        = sys_access,
  [__SYS_PIPE]          = sys_pipe,
  [__SYS_MMAP]          = sys_mmap,
  [__SYS_SELECT]        = sys_select,
  [__SYS_SIGSUSPEND]    = sys_sigsuspend,
  [__SYS_KILL]          = sys_kill,
  [__SYS_READLINK]      = sys_readlink,
  [__SYS_TIMES]         = sys_times,
  [__SYS_MOUNT]         = sys_mount,
  [__SYS_GETHOSTBYNAME] = sys_gethostbyname,
  [__SYS_SETITIMER]     = sys_setitimer,
  [__SYS_RENAME]        = sys_rename,
  [__SYS_CHOWN]         = sys_chown,
  [__SYS_UTIME]         = sys_utime,
  [__SYS_SYMLINK]       = sys_symlink,
  [__SYS_IPC_SEND]      = sys_ipc_send,
  [__SYS_IPC_SENDV]     = sys_ipc_sendv,
};

int32_t
sys_dispatch(struct Thread *my_thread)
{
  int num;

  if ((num = sys_arch_get_num(my_thread)) < 0)
    return num;

  if ((num < (int) ARRAY_SIZE(syscalls)) && syscalls[num]) {
    int r = syscalls[num](my_thread);

    // if (r < 0) {
    //   struct Process *my_process = my_thread->process;
    //   cprintf("[%d %s] syscall(%d) -> %d\n",  my_process->pid, my_process->name, num, r);
    // }
      
    return r;
  }

  cprintf("Unknown system call %d\n", num);

  return -ENOSYS;
}

/*
 * ----------------------------------------------------------------------------
 * Helper functions
 * ----------------------------------------------------------------------------
 */

static int
sys_arg_int(struct Thread *my_thread, int n, int *ip)
{
  *ip = sys_arch_get_arg(my_thread, n);
  return 0;
}

static int
sys_arg_uint(struct Thread *my_thread, int n, size_t *ip)
{
  *ip = sys_arch_get_arg(my_thread, n);
  return 0;
}

static int
sys_arg_short(struct Thread *my_thread, int n, short *ip)
{
  *ip = (short) sys_arch_get_arg(my_thread, n);
  return 0;
}

static int
sys_arg_ushort(struct Thread *my_thread, int n, unsigned short *ip)
{
  *ip = (unsigned short) sys_arch_get_arg(my_thread, n);
  return 0;
}

static int
sys_arg_ulong(struct Thread *my_thread, int n, unsigned long *ip)
{
  *ip = (unsigned long) sys_arch_get_arg(my_thread, n);
  return 0;
}

/**
 * Fetch the nth system call argument as pointer to a buffer of the specified
 * length. Check that the pointer is valid and the user has right permissions.
 * 
 * @param n    The argument number.
 * @param pp   Pointer to the memory address to store the argument value.
 * @param len  The length of the memory region pointed to.
 * @param perm The permissions to be checked.
 * 
 * @retval 0 on success.
 * @retval -EFAULT if the arguments doesn't point to a valid memory region.
 */
static int32_t
sys_arg_va(struct Thread *my_thread, int n, uintptr_t *pp, int can_be_null)
{ 
  uintptr_t ptr = sys_arch_get_arg(my_thread, n);
  // int r;

  if (!ptr) {
    if (can_be_null) {
      *pp = 0;
      return 0;
    }
    return -EFAULT;
  }

  *pp = ptr;

  return 0;
}

static int32_t
sys_arg_buf(struct Thread *my_thread, int n, void **store, size_t len)
{ 
  uintptr_t va = sys_arch_get_arg(my_thread, n);
  void *p;
  int r;

  if (va == 0) {
    *store = NULL;
    return 0;
  }

  if ((p = k_malloc(len)) == NULL)
    return -ENOMEM;

  if ((r = vm_space_copy_in(my_thread->process->vm, p, va, len)) < 0) {
    k_free(p);
    return r;
  }

  *store = p;

  return 0;
}

// Fetch the nth system call argument as a C string pointer. Check that the
// pointer is valid, the user has right permissions and the string is properly
// terminated. If strp is not null, allocate a temporary buffer to copy the
// string into. Tha caller must deallocate this buffer by calling k_free().
static int32_t
sys_arg_str(struct Thread *my_thread, int n, size_t max, char **strp)
{
  uintptr_t va = sys_arch_get_arg(my_thread, n);
  char *s;
  int r;

  if ((s = k_malloc(max)) == NULL)
    return -ENOMEM;

  if ((r = vm_space_copy_in_string(my_thread->process->vm, s, va, max)) < 0) {
    k_free(s);
    return r;
  }

  *strp = s;

  return 0;
}

static int
sys_copy_out(struct Thread *my_thread, const void *src, uintptr_t va, size_t n)
{
  return vm_space_copy_out(my_thread->process->vm, src, va, n);
}

/*
 * ----------------------------------------------------------------------------
 * Process system calls
 * ----------------------------------------------------------------------------
 */

sys_ret_t
sys_fork(struct Thread *my_thread)
{
  int r, shared;

  if ((r = sys_arg_int(my_thread, 0, &shared)) < 0)
    return r;
  
  return process_copy(0);
}

sys_ret_t
sys_exec(struct Thread *my_thread)
{
  char *path;
  uintptr_t argv, envp;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 1, &argv, 0)) < 0)
    goto out2;
  if ((r = sys_arg_va(my_thread, 2, &envp, 0)) < 0)
    goto out2;

  //cprintf("Running %s\n", path);

  r = process_exec(path, argv, envp);

out2:
  k_free(path);
out1:
  return r;
}

sys_ret_t
sys_getpgid(struct Thread *my_thread)
{
  pid_t pid;
  int r;
  
  if ((r = sys_arg_int(my_thread, 0, &pid)) < 0)
    return r;

  return process_get_gid(pid);
}

sys_ret_t
sys_setpgid(struct Thread *my_thread)
{
  pid_t pid, pgid;
  int r;
  
  if ((r = sys_arg_int(my_thread, 0, &pid)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 1, &pgid)) < 0)
    return r;

  return process_set_gid(pid, pgid);
}

sys_ret_t
sys_wait(struct Thread *my_thread)
{
  pid_t pid;
  uintptr_t stat_va;
  int r, stat, options;
  
  if ((r = sys_arg_int(my_thread, 0, &pid)) < 0)
    return r;
  if ((r = sys_arg_va(my_thread, 1, &stat_va, 1)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 2, &options)) < 0)
    return r;

  if ((r = process_wait(pid, &stat, options)) < 0)
    return r;

  //cprintf("waited %d\n", r);

  if (!stat_va)
    return r;

  pid = r;

  if ((r = sys_copy_out(my_thread, &stat, stat_va, sizeof stat)) < 0)
    return r;

  return pid;
}

sys_ret_t
sys_exit(struct Thread *my_thread)
{
  int status, r;
  
  if ((r = sys_arg_int(my_thread, 0, &status)) < 0)
    return r;

  process_destroy((status & 0xFF) << 8);
  // Should not return
  return 0;
}

sys_ret_t
sys_getpid(struct Thread *my_thread)
{
  return my_thread->process->pid;
}

sys_ret_t
sys_getuid(struct Thread *my_thread)
{
  return my_thread->process->ruid;
}

sys_ret_t
sys_geteuid(struct Thread *my_thread)
{
  return my_thread->process->euid;
}

sys_ret_t
sys_getgid(struct Thread *my_thread)
{
  return my_thread->process->rgid;
}

sys_ret_t
sys_getegid(struct Thread *my_thread)
{
  return my_thread->process->egid;
}

sys_ret_t
sys_getppid(struct Thread *my_thread)
{
  // TODO: lock!

  struct Process *current = my_thread->process,
                 *parent  = current->parent;

  return parent ? parent->pid : current->pid;
}

sys_ret_t
sys_umask(struct Thread *my_thread)
{
  struct Process *proc = my_thread->process;
  mode_t cmask;
  int r;

  if ((r = sys_arg_ulong(my_thread, 0, &cmask)) < 0)
    return r;

  r = proc->cmask & (S_IRWXU | S_IRWXG | S_IRWXO);
  proc->cmask = cmask;

  return r;
}

sys_ret_t
sys_times(struct Thread *my_thread)
{
  uintptr_t times_va;
  struct tms times;
  int r;

  if ((r = sys_arg_va(my_thread, 0, &times_va, 0)) < 0)
    return r;

  process_get_times(my_thread->process, &times);

  return sys_copy_out(my_thread, &times, times_va, sizeof times);
}

sys_ret_t
sys_nanosleep(struct Thread *my_thread)
{
  struct timespec *rqtp, rmt;
  uintptr_t rmt_va;
  int r;

  if ((r = sys_arg_buf(my_thread, 0, (void **) &rqtp, sizeof *rqtp)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 1, &rmt_va, 1)) < 0)
    goto out2;

  r = time_nanosleep(rqtp, &rmt);

  if ((r == -EINTR) && rmt_va) {
    int r_copy = sys_copy_out(my_thread, &rmt, rmt_va, sizeof rmt);
    if (r_copy < 0)
      r = r_copy;
  }

out2:
  if (rqtp != NULL)
    k_free(rqtp);
out1:
  return r;
}

/*
 * ----------------------------------------------------------------------------
 * Path name system calls
 * ----------------------------------------------------------------------------
 */

sys_ret_t
sys_mount(struct Thread *my_thread)
{
  char *type, *path;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &type)) < 0)
    goto out1;
  if ((r = sys_arg_str(my_thread, 1, PATH_MAX, &path)) < 0)
    goto out2;

  r = fs_mount(type, path);

  k_free(path);
out2:
  k_free(type);
out1:
  return r;
}

sys_ret_t
sys_chdir(struct Thread *my_thread)
{
  char *path;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    return r;

  r = fs_chdir(path);

  k_free(path);
  return r;
}

sys_ret_t
sys_chmod(struct Thread *my_thread)
{
  char *path;
  mode_t mode;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0) {
    //cprintf("%s\n", my_thread->process->name);
    goto out1;
  }

  if ((r = sys_arg_ulong(my_thread, 1, &mode)) < 0)
    goto out2;

  r = fs_chmod(path, mode);

out2:
  k_free(path);
out1:
  return r;
}

sys_ret_t
sys_open(struct Thread *my_thread)
{
  struct Connection *file;
  char *path;
  int oflag, r;
  mode_t mode;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    goto out1;
  if ((r = sys_arg_int(my_thread, 1, &oflag)) < 0)
    goto out2;
  if ((r = sys_arg_ulong(my_thread, 2, &mode)) < 0)
    goto out2;

  //cprintf("open %s\n", path);

  if ((r = fs_open(path, oflag, mode, &file)) < 0) {
    //cprintf("[k] failed open %s\n", path);
    goto out2;
  }

  r = fd_alloc(my_thread->process, file, 0);

  //cprintf("[k] opened %s -> %d\n", path, r);

  connection_unref(file);
out2:
  k_free(path);
out1:
  return r;
}

sys_ret_t
sys_link(struct Thread *my_thread)
{
  char *path1, *path2;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path1)) < 0)
    goto out1;
  if ((r = sys_arg_str(my_thread, 1, PATH_MAX, &path2)) < 0)
    goto out2;

  r = fs_link(path1, path2);

  k_free(path2);
out2:
  k_free(path1);
out1:
  return r;
}

sys_ret_t
sys_rename(struct Thread *my_thread)
{
  char *path1, *path2;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path1)) < 0)
    goto out1;
  if ((r = sys_arg_str(my_thread, 1, PATH_MAX, &path2)) < 0)
    goto out2;

  r = fs_rename(path1, path2);

  k_free(path2);
out2:
  k_free(path1);
out1:
  return r;
}

sys_ret_t
sys_mknod(struct Thread *my_thread)
{
  char *path;
  mode_t mode;
  dev_t dev;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    goto out1;
  if ((r = sys_arg_ulong(my_thread, 1, &mode)) < 0)
    goto out2;
  if ((r = sys_arg_short(my_thread, 2, &dev)) < 0)
    goto out2;
  
  r = fs_create(path, mode, dev, NULL);

out2:
  k_free(path);
out1:
  return r;
}

sys_ret_t
sys_unlink(struct Thread *my_thread)
{
  char *path;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    return r;

  //cprintf("unlink %s\n", path);

  r = fs_unlink(path);

  k_free(path);
  return r;
}

sys_ret_t
sys_rmdir(struct Thread *my_thread)
{
  char *path;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    return r;

  r = fs_rmdir(path);

  k_free(path);
  return r;
}

sys_ret_t
sys_readlink(struct Thread *my_thread)
{
  size_t buf_size;
  uintptr_t buf_va;
  int r;
  char *path, *buf;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    goto out1;
  if ((r = sys_arg_uint(my_thread, 2, &buf_size)) < 0)
    goto out2;
  if ((r = sys_arg_va(my_thread, 1, &buf_va, 0)) < 0)
    goto out2;

  if ((buf = (char *) k_malloc(NAME_MAX+1)) == NULL) {
    r = -ENOMEM;
    goto out2;
  }

  if ((r = fs_readlink(path, (uintptr_t) buf, NAME_MAX)) < 0)
    goto out3;

  buf_size = MIN(buf_size, (size_t) r);

  if ((r = sys_copy_out(my_thread, buf, buf_va, buf_size)) < 0)
    goto out3;

  r = buf_size;

out3:
  k_free(buf);
out2:
  k_free(path);
out1:
  return r;
}

sys_ret_t
sys_access(struct Thread *my_thread)
{
  char *path;
  int r, amode;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    goto out1;
  if ((r = sys_arg_int(my_thread, 1, &amode)) < 0)
    goto out2;

  r = fs_access(path, amode);

out2:
  k_free(path);
out1:
  return r;
}

/*
 * ----------------------------------------------------------------------------
 * File descriptor system calls
 * ----------------------------------------------------------------------------
 */

sys_ret_t
sys_fchdir(struct Thread *my_thread)
{
  struct Connection *file;
  int r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    return r;

  if ((file = fd_lookup(my_thread->process, fd)) == NULL)
    return -EBADF;

  r = connection_chdir(file);

  connection_unref(file);

  return r;
}

sys_ret_t
sys_close(struct Thread *my_thread)
{
  int r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    return r;

  r = fd_close(my_thread->process, fd);

  //cprintf("[k] close %d -> %d\n", fd, r);

  return r;
}

sys_ret_t
sys_fcntl(struct Thread *my_thread)
{
  struct Connection *file;
  int cmd, r, arg, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 1, &cmd)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 2, &arg)) < 0)
    return r;

  // if (fd > 10) {
  //   k_irq_disable();
  //   monitor(my_thread->process->task->tf);
  // }

  if ((file = fd_lookup(my_thread->process, fd)) == NULL)
    return -EBADF;

  switch (cmd) {
  case F_DUPFD:
    r = fd_alloc(my_thread->process, file, arg);
    break;
  case F_GETFL:
    r = connection_get_flags(file);
    break;
  case F_SETFL:
    r = connection_set_flags(file, arg);
    break;
  case F_GETFD:
    r = fd_get_flags(my_thread->process, fd);
    break;
  case F_SETFD:
    r = fd_set_flags(my_thread->process, fd, arg);
    break;
  case F_DUPFD_CLOEXEC:
    r = fd_alloc(my_thread->process, file, arg);
    if (r >= 0)
      fd_set_flags(my_thread->process, r, FD_CLOEXEC);
    break;

  case F_GETOWN:
  case F_SETOWN:
  case F_GETLK:
  case F_SETLK:
  case F_SETLKW:
    cprintf("TODO: fcntl(%d)\n", cmd);
    r = -ENOSYS;
    break;

  default:
    cprintf("TODOddd: fcntl(%d)\n", cmd);
    r = -EINVAL;
    break;
  }

  connection_unref(file);

  return r;
}

sys_ret_t
sys_select(struct Thread *my_thread)
{
  int r, fd, nfds;
  fd_set *readfds, *writefds, *errorfds;
  struct timeval *timeout;

  //cprintf("sys_select()\n");

  if ((r = sys_arg_int(my_thread, 0, &nfds)) < 0)
    goto out1;
  if ((r = sys_arg_buf(my_thread, 1, (void *) &readfds, sizeof(*readfds))) < 0)
    goto out1;
  if ((r = sys_arg_buf(my_thread, 2, (void *) &writefds, sizeof(*writefds))) < 0)
    goto out2;
  if ((r = sys_arg_buf(my_thread, 3, (void *) &errorfds, sizeof(*errorfds))) < 0)
    goto out3;
  if ((r = sys_arg_buf(my_thread, 4, (void *) &timeout, sizeof(*timeout))) < 0)
    goto out4;

  r = 0;

  for (fd = 0; fd < FD_SETSIZE; fd++) {
    struct Connection *file;

    // TODO: writefds
    // TODO: errorfds
    // TODO: timeout

    if ((readfds == NULL) || !FD_ISSET(fd, readfds))
      continue;

    if ((file = fd_lookup(my_thread->process, fd)) == NULL) {
      r = -EBADF;
      break;
    }

    r += connection_select(file, timeout);

    connection_unref(file);
  }

out4:
  if (errorfds != NULL)
    k_free(errorfds);
out3:
  if (writefds != NULL)
    k_free(writefds);
out2:
  if (readfds != NULL)  
    k_free(readfds);
out1:
  return r;
}

/*
 * ----------------------------------------------------------------------------
 * Net system calls
 * ----------------------------------------------------------------------------
 */

sys_ret_t
sys_socket(struct Thread *my_thread)
{
  int r;
  int domain;
  int type;
  int protocol;
  struct Connection *file;

  if ((r = sys_arg_int(my_thread, 0, &domain)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 1, &type)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 2, &protocol)) < 0)
    return r;

  if ((r = net_socket(domain, type, protocol, &file)) != 0)
    return r;

  r = fd_alloc(my_thread->process, file, 0);

  connection_unref(file);
  return r;
}

sys_ret_t
sys_bind(struct Thread *my_thread)
{
  struct Connection *file;
  struct sockaddr *address;
  socklen_t address_len;
  int r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    return r;
  if ((r = sys_arg_va(my_thread, 1, (uintptr_t *) &address, 0)) < 0)
    return r;
  if ((r = sys_arg_ulong(my_thread, 2, &address_len)) < 0)
    return r;
  
  if ((file = fd_lookup(my_thread->process, fd)) == NULL)
    return -EBADF;

  r = net_bind(file, address, address_len);

  connection_unref(file);

  return r;
}

sys_ret_t
sys_connect(struct Thread *my_thread)
{
  struct Connection *file;
  struct sockaddr *address;
  socklen_t address_len;
  int r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    goto out1;
  if ((r = sys_arg_buf(my_thread, 1, (void *) &address, sizeof(*address))) < 0)
    goto out1;
  if (address == NULL) {
    r = -EFAULT;
    goto out1;
  }
  if ((r = sys_arg_ulong(my_thread, 2, &address_len)) < 0)
    goto out2;

  if ((file = fd_lookup(my_thread->process, fd)) == NULL) {
    r = -EBADF;
    goto out2;
  }

  r = net_connect(file, address, address_len);

  connection_unref(file);

out2:
  if (address != NULL)
    k_free(address);
out1:
  return r;
}

sys_ret_t
sys_listen(struct Thread *my_thread)
{
  struct Connection *file;
  int backlog, r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 1, &backlog)) < 0)
    return r;

  if ((file = fd_lookup(my_thread->process, fd)) == NULL)
    return -EBADF;

  r = net_listen(file, backlog);

  connection_unref(file);

  return r;
}

sys_ret_t
sys_accept(struct Thread *my_thread)
{
  struct Connection *sockf, *connf;
  uintptr_t address_va, address_len_va;
  struct sockaddr address;
  socklen_t address_len;
  int r, fd, conn_fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 1, &address_va, 1)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 2, &address_len_va, 1)) < 0)
    goto out1;

  if ((sockf = fd_lookup(my_thread->process, fd)) == NULL) {
    r = -EBADF;
    goto out1;
  }

  if ((conn_fd = r = net_accept(sockf, &address, &address_len, &connf)) < 0)
    goto out2;

  if ((r = fd_alloc(my_thread->process, connf, 0)) < 0)
    goto out3;

  if (address_va && (r = sys_copy_out(my_thread, &address, address_va,
                                      sizeof(address))) < 0)
    goto out3;
  if (address_len_va && (r = sys_copy_out(my_thread, &address_len, address_len_va,
                                          sizeof(address_len))) < 0)
    goto out3;

  r = conn_fd;

out3:
  connection_unref(connf);
out2:
  connection_unref(sockf);
out1:
  return r;
}

sys_ret_t
sys_recvfrom(struct Thread *my_thread)
{
  struct Connection *file;
  uintptr_t buffer_va;
  size_t length;
  int flags;
  struct sockaddr address;
  socklen_t address_len;
  uintptr_t address_va, address_len_va;
  int r, fd;
  ssize_t nread;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    return r;
  if ((r = sys_arg_uint(my_thread, 2, &length)) < 0)
    return r;
  if ((r = sys_arg_va(my_thread, 1, &buffer_va, 0)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 3, &flags)) < 0)
    return r;
  if ((r = sys_arg_va(my_thread, 4, &address_va, 1)) < 0)
    return r;
  if ((r = sys_arg_va(my_thread, 5, &address_len_va, 1)) < 0)
    return r;

  if ((file = fd_lookup(my_thread->process, fd)) == NULL)
    return -EBADF;

  if ((nread = r = net_recvfrom(file, buffer_va, length, flags, &address, &address_len)) < 0)
    return r;

  connection_unref(file);

  if (address_va && (r = sys_copy_out(my_thread, &address, address_va,
                                      sizeof(address))) < 0)
    return r;
  if (address_len_va && (r = sys_copy_out(my_thread, &address_len, address_len_va,
                                          sizeof(address_len))) < 0)
    return r;

  return nread;
}

sys_ret_t
sys_sendto(struct Thread *my_thread)
{
  struct Connection *file;
  uintptr_t message_va;
  size_t length;
  int flags;
  struct sockaddr *dest_addr;
  socklen_t dest_len;
  int r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    goto out1;
  if ((r = sys_arg_uint(my_thread, 2, &length)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 1, &message_va, 0)) < 0)
    goto out1;
  if ((r = sys_arg_int(my_thread, 3, &flags)) < 0)
    goto out1;
  if ((r = sys_arg_ulong(my_thread, 5, &dest_len)) < 0)
    goto out2;
  if ((r = sys_arg_buf(my_thread, 4, (void **) &dest_addr, dest_len)) < 0)
    goto out1;

  if ((file = fd_lookup(my_thread->process, fd)) == NULL) {
    r = -EBADF;
    goto out2;
  }

  r = net_sendto(file, message_va, length, flags, dest_addr, dest_len);

  connection_unref(file);

out2:
  if (dest_addr != NULL)
    k_free(dest_addr);
out1:
  return r;
}

sys_ret_t
sys_setsockopt(struct Thread *my_thread)
{
  struct Connection *file;
  int level;
  int option_name;
  void *option_value;
  socklen_t option_len;
  int r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    goto out1;
  if ((r = sys_arg_int(my_thread, 1, &level)) < 0)
    goto out1;
  if ((r = sys_arg_int(my_thread, 2, &option_name)) < 0)
    goto out1;
  if ((r = sys_arg_ulong(my_thread, 4, &option_len)) < 0)
    goto out1;
  if ((r = sys_arg_buf(my_thread, 3, (void **) &option_value, option_len)) < 0)
    goto out1;

  if ((file = fd_lookup(my_thread->process, fd)) == NULL) {
    r = -EBADF;
    goto out2;
  }

  r = net_setsockopt(file, level, option_name, option_value, option_len);

  connection_unref(file);

out2:
  if (option_value != NULL)
    k_free(option_value);
out1:
  return r;
}

sys_ret_t
sys_gethostbyname(struct Thread *my_thread)
{
  char *name;
  ip_addr_t addr;
  uintptr_t addr_va;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &name)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 1, &addr_va, 0)) < 0)
    goto out2;

  if ((r = net_gethostbyname(name, &addr)) < 0)
    goto out2;

  r = sys_copy_out(my_thread, &addr, addr_va, sizeof addr);

out2:
  k_free(name);
out1:
  return r;
}

/*
 * ----------------------------------------------------------------------------
 * Signal system calls
 * ----------------------------------------------------------------------------
 */

sys_ret_t
sys_sigaction(struct Thread *my_thread)
{
  int sig;
  uintptr_t stub;
  struct sigaction *act, oact;
  uintptr_t oact_va;
  int r;

  if ((r = sys_arg_int(my_thread, 0, &sig)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 1, &stub, 1)) < 0)
    goto out1;
  if ((r = sys_arg_buf(my_thread, 2, (void *) &act, sizeof *act)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 3, &oact_va, 1)) < 0)
    goto out2;

  if ((r = signal_action_change(sig, stub, act, &oact)) < 0)
    goto out2;

  if (oact_va)
    r = sys_copy_out(my_thread, &oact, oact_va, sizeof oact);

out2:
  if (act != NULL)
    k_free(act);
out1:
  return r;
}

sys_ret_t
sys_sigreturn(struct Thread *my_thread)
{
  return signal_return();
}

sys_ret_t
sys_sigpending(struct Thread *my_thread)
{
  uintptr_t set_va;
  sigset_t set;
  int r;

  if ((r = sys_arg_va(my_thread, 0, &set_va, 0)) < 0)
    return r;

  if ((r = signal_pending(&set)) < 0)
    return r;

  if (set_va && ((r = sys_copy_out(my_thread, &set, set_va, sizeof set)) < 0))
    return r;
  
  return 0;
}

sys_ret_t
sys_sigprocmask(struct Thread *my_thread)
{
  sigset_t *set, oset;
  uintptr_t oset_va;
  int how, r;

  if ((r = sys_arg_int(my_thread, 0, &how)) < 0)
    goto out1;
  if ((r = sys_arg_buf(my_thread, 1, (void **) &set, sizeof *set)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 2, &oset_va, 1)) < 0)
    goto out2;

  if ((r = signal_mask_change(how, set, &oset)) < 0)
    goto out2;

  if ((oset_va && ((r = sys_copy_out(my_thread, &oset, oset_va, sizeof oset)) < 0)))
    goto out2;

  r = 0;

out2:
  if (set != NULL)
    k_free(set);
out1:
  return r;
}

sys_ret_t
sys_sigsuspend(struct Thread *my_thread)
{
  sigset_t *mask;
  int r;

  if ((r = sys_arg_buf(my_thread, 0, (void **) &mask, sizeof *mask)) < 0)
    return r;
  if (mask == NULL)
    return -EFAULT;

  r = signal_suspend(mask);

  k_free(mask);

  return r;
}

sys_ret_t
sys_kill(struct Thread *my_thread)
{
  pid_t pid;
  int sig, r;

  if ((r = sys_arg_int(my_thread, 0, &pid)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 1, &sig)) < 0)
    return r;

  return signal_generate(pid, sig, 0);
}

/*
 * ----------------------------------------------------------------------------
 * Miscellaneous system calls
 * ----------------------------------------------------------------------------
 */

sys_ret_t
sys_clock_time(struct Thread *my_thread)
{
  clockid_t clock_id;
  uintptr_t prev_va;
  struct timespec timespec;
  int r;
  
  if ((r = sys_arg_ulong(my_thread, 0, &clock_id)) < 0)
    return r;
  if ((r = sys_arg_va(my_thread, 1, &prev_va, 1)) < 0)
    return r;

  if ((r = time_get(clock_id, &timespec)) == 0)
    r = sys_copy_out(my_thread, &timespec, prev_va, sizeof(struct timespec));

  return r;
}

sys_ret_t
sys_sbrk(struct Thread *my_thread)
{
  k_panic("deprecated!\n");
  return -ENOSYS;
}

sys_ret_t
sys_uname(struct Thread *my_thread)
{
  extern struct utsname utsname;  // defined in main.c

  uintptr_t va;
  int r;

  if ((r = sys_arg_va(my_thread, 0, &va, 0)) < 0)
    return r;

  return sys_copy_out(my_thread, &utsname, va, sizeof utsname);
}

sys_ret_t
sys_test(struct Thread *my_thread)
{
  int i, r;

  for (i = 0; i < 6; i++) {
    int arg;

    if ((r = sys_arg_int(my_thread, i, &arg)) < 0)
      return r;
    cprintf("[%d]: %d\n", i, arg);
  }
  return 0;
}

sys_ret_t
sys_mmap(struct Thread *my_thread)
{
  uintptr_t addr;
  size_t n;
  int prot;
  int r;

  if ((r = sys_arg_uint(my_thread, 0, &addr)) < 0)
    return r;
  if ((r = sys_arg_uint(my_thread, 1, &n)) < 0)
    return r;
  if ((r = sys_arg_int(my_thread, 2, &prot)) < 0)
    return r;

  return (sys_ret_t) vm_space_map(my_thread->process->vm, addr, n, prot | VM_USER);
}

sys_ret_t
sys_pipe(struct Thread *my_thread)
{
  struct Process *my_process = my_thread->process;
  uintptr_t fd_va;
  struct Connection *read_file, *write_file;
  int fd[2];
  int r;

  if ((r = sys_arg_va(my_thread, 0, &fd_va, 0)) < 0)
    goto out1;

  if ((r = pipe_open(&read_file, &write_file)) < 0)
    goto out1;

  if ((fd[0] = r = fd_alloc(my_process, read_file, 0)) < 0)
    goto out2;
  if ((fd[1] = r = fd_alloc(my_process, write_file, 0)) < 0)
    goto out2;

  if ((r = sys_copy_out(my_thread, fd, fd_va, sizeof fd)) < 0)
    goto out2;

  r = 0;

out2:
  connection_unref(read_file);
  connection_unref(write_file);
out1:
  return r;
}


sys_ret_t
sys_setitimer(struct Thread *my_thread)
{
  struct itimerval *value, ovalue;
  uintptr_t ovalue_va;
  int which, r;

  if ((r = sys_arg_int(my_thread, 0, &which)) < 0)
    goto out1;
  if ((r = sys_arg_buf(my_thread, 1, (void **) &value, sizeof *value)) < 0)
    goto out1;
  if ((r = sys_arg_va(my_thread, 2, &ovalue_va, 1)) < 0)
    goto out2;
    
  if ((r = process_set_itimer(which, value, &ovalue)) < 0)
    goto out2;

  if ((ovalue_va && ((r = sys_copy_out(my_thread, &ovalue, ovalue_va, sizeof ovalue)) < 0)))
    goto out2;

  r = 0;

out2:
  if (value != NULL)
    k_free(value);
out1:
  return r;
}

sys_ret_t
sys_chown(struct Thread *my_thread)
{
  char *path;
  uid_t uid;
  gid_t gid;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    goto out1;

  if ((r = sys_arg_ushort(my_thread, 1, &uid)) < 0)
    goto out2;
  if ((r = sys_arg_ushort(my_thread, 2, &gid)) < 0)
    goto out2;

  r = fs_chown(path, uid, gid);

out2:
  k_free(path);
out1:
  return r;
}

int32_t
sys_symlink(struct Thread *my_thread)
{
  char *path1, *path2;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path1)) < 0)
    goto out1;
  if ((r = sys_arg_str(my_thread, 1, PATH_MAX, &path2)) < 0)
    goto out2;

  r = fs_symlink(path1, path2);

  k_free(path2);
out2:
  k_free(path1);
out1:
  return r;
}

int32_t
sys_utime(struct Thread *my_thread)
{
  char *path;
  uintptr_t times_va;
  int r;

  if ((r = sys_arg_str(my_thread, 0, PATH_MAX, &path)) < 0)
    goto out1;

  if ((r = sys_arg_va(my_thread, 2, &times_va, 1)) < 0)
    goto out2;

  if (times_va) {
    struct utimbuf *times;

    if ((r = sys_arg_buf(my_thread, 1, (void **) &times, sizeof *times)) < 0)
      goto out2;

    r = fs_utime(path, times);

    k_free(times);
  } else {
    r = fs_utime(path, NULL);
  }

out2:
  k_free(path);
out1:
  return r;
}

int32_t
sys_ipc_send(struct Thread *my_thread)
{
  struct Connection *file;
  uintptr_t smsg, rmsg;
  size_t sbytes, rbytes;
  int r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    return r;
  if ((r = sys_arg_va(my_thread, 1, &smsg, 1)) < 0)
    return r;
  if ((r = sys_arg_uint(my_thread, 2, &sbytes)) < 0)
    return r;
   if ((r = sys_arg_va(my_thread, 3, &rmsg, 1)) < 0)
    return r;
  if ((r = sys_arg_uint(my_thread, 4, &rbytes)) < 0)
    return r;

  if ((file = fd_lookup(my_thread->process, fd)) == NULL)
    return -EBADF;

  r = connection_send(file, (void *) smsg, sbytes, (void *) rmsg, rbytes);

  connection_unref(file);

  return r;
}

int32_t
sys_ipc_sendv(struct Thread *my_thread)
{
  struct Connection *file;

  struct iovec *send_iov, *recv_iov;
  int send_iov_cnt, recv_iov_cnt;

  int r, fd;

  if ((r = sys_arg_int(my_thread, 0, &fd)) < 0)
    goto out1;
  if ((r = sys_arg_int(my_thread, 2, &send_iov_cnt)) < 0)
    goto out1;
  if ((r = sys_arg_int(my_thread, 4, &recv_iov_cnt)) < 0)
    goto out1;

  if (send_iov_cnt > 0) {
    if ((r = sys_arg_buf(my_thread, 1, (void *) &send_iov, send_iov_cnt * sizeof(struct iovec))) < 0)
      goto out1;
  } else {
    send_iov = NULL;
  }

  if (recv_iov_cnt > 0) {
    if ((r = sys_arg_buf(my_thread, 3, (void *) &recv_iov, recv_iov_cnt * sizeof(struct iovec))) < 0)
      goto out2;
  } else {
    recv_iov = NULL;
  }

  if ((file = fd_lookup(my_thread->process, fd)) == NULL) {
    r = -EBADF;
    goto out3;
  }

  r = connection_sendv(file, send_iov, send_iov_cnt, recv_iov, recv_iov_cnt);

  connection_unref(file);

out3:
  if (recv_iov != NULL)
    k_free(recv_iov);
out2:
  if (send_iov != NULL)
    k_free(send_iov);
out1:
  return r;
}