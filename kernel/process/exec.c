#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/mman.h>

#include <kernel/console.h>
#include <kernel/object_pool.h>
#include <kernel/elf.h>
#include <kernel/fs/fs.h>
#include <kernel/fd.h>
#include <kernel/mm/memlayout.h>
#include <kernel/vm.h>
#include <kernel/page.h>
#include <kernel/process.h>
#include <kernel/vmspace.h>
#include <kernel/types.h>
#include <kernel/core/irq.h>
#include <kernel/signal.h>
#include <kernel/ipc.h>
#include <stdio.h>
#include <sys/fcntl.h>

#include "process_private.h"

#define STACK_BOTTOM  (VIRT_USTACK_TOP - USTACK_SIZE)
#define STACK_PROT    (PROT_READ | PROT_WRITE | VM_USER)

static int
user_stack_put(struct VMSpace *vm, const void *buf, size_t n, uintptr_t *va_p)
{
  uintptr_t va = ROUND_DOWN(*va_p - n, sizeof(uintptr_t));
  int r;

  if (va < STACK_BOTTOM)
    return -E2BIG;

  if ((r = vm_space_copy_out(vm, buf, va, n)) < 0) 
    return r;

  *va_p = va;

  return 0;
}

static int
user_stack_put_string(struct VMSpace *vm, const char *s, uintptr_t *va_p)
{
  return user_stack_put(vm, s, strlen(s) + 1, va_p);
}

#define VEC_MAX 255

static int
user_stack_put_strings(struct VMSpace *vm, char *const args[],
                       uintptr_t *args_va, uintptr_t *va_p, int *argc_p)
{
  int i, r;
  uintptr_t va;

  for (va = *va_p, i = 0; args[i] != NULL; i++) {
    if (i > VEC_MAX)
      return -E2BIG;

    if ((r = user_stack_put_string(vm, args[i], &va)))
      return r;

    args_va[i] = va;
  }
  args_va[i] = (uintptr_t) NULL;

  *va_p = va;
  *argc_p = i;

  return 0;
}

static int
user_stack_put_vector(struct VMSpace *vm, uintptr_t *vec, int count,
                      uintptr_t *va_p)
{
  return user_stack_put(vm, vec, (count + 1) * sizeof(uintptr_t), va_p);
}

struct ExecContext {
  struct Connection    *file;
  struct VMSpace *vm;
  uintptr_t      *argv;
  int             argc;
  uintptr_t      *envp;
  int             envc;
  uintptr_t       argv_va;
  uintptr_t       env_va;
  uintptr_t       sp_va;
  uintptr_t       entry_va;
};

int
user_stack_init(char *const argv[], char *const envp[], struct ExecContext *e)
{
  uintptr_t va;
  int r;

  va = vm_space_map(e->vm, STACK_BOTTOM, USTACK_SIZE, STACK_PROT);
  if (va != STACK_BOTTOM)
    return (int) va;

  // Copy args and environment.
  va = VIRT_USTACK_TOP;

  // Copy the environment strings
  if ((r = user_stack_put_strings(e->vm, envp, e->envp, &va, &e->envc)) != 0)
    return r;
  
  // Copy the initial argument strings (additional arguments may be put later)
  if ((r = user_stack_put_strings(e->vm, argv, e->argv, &va, &e->argc)) != 0)
    return r;

  e->sp_va = va;

  return 0;
}

static int
user_stack_finalize(struct ExecContext *ctx)
{
  uintptr_t usp = ctx->sp_va;
  int r;

  // Put the final environment vector
  if ((r = user_stack_put_vector(ctx->vm, ctx->envp, ctx->envc, &usp)) < 0)
    return r;
  ctx->env_va = usp;

  // Put the final arguments vector
  if ((r = user_stack_put_vector(ctx->vm, ctx->argv, ctx->argc, &usp)) < 0)
    return r;
  ctx->argv_va = usp;

  // Stack must be aligned to an 8-byte boundary in order for variadic args
  // to properly work (at least on ARM)!
  usp = ROUND_DOWN(usp, 8);
  ctx->sp_va = usp;

  return 0;
}

static int
resolve_file(struct Connection *file, char *p, struct ExecContext *ctx, char **pp)
{
  char buf[1024];
  struct stat stat;
  int i, r, start;

  if ((r = connection_stat(file, &stat)) < 0)
    return r;

  if (!S_ISREG(stat.st_mode))
    return -ENOENT;

  // FIXME: check permission

  if ((stat.st_mode & (S_IXUSR | S_IXGRP | S_IXOTH)) == 0)
    return -EPERM;

  connection_seek(file, 0, SEEK_SET);
  if ((r = connection_read(file, (uintptr_t) buf, 1024)) < 0) {
    return r;
  }

  if ((r < 3) || (buf[0] != '#') || (buf[1] != '!')) {
    *pp = NULL;
    return 0;
  }

  // Skip whitespace
  for (start = 2; start < r; start++)
    if ((buf[start] != ' ') && (buf[start] != '\t'))
      break;

  if (start == r || buf[start] == '\n') {
    *pp = NULL;
    return 0;
  }

  for (i = start ; i < r; i++)
    if ((buf[i] == ' ') || (buf[i] == '\t') || (buf[i] == '\n'))
      break;
  buf[i] = '\0';

  if (ctx->argc > VEC_MAX)
    return -E2BIG;
  
  if ((r = user_stack_put_string(ctx->vm, p, &ctx->sp_va)) < 0)
    return r;

  for (i = ctx->argc; i > 0; i--)
    ctx->argv[i + 1] = ctx->argv[i];
  ctx->argv[1] = ctx->sp_va;
  ctx->argc++;

  if ((p = k_malloc(strlen(&buf[start]) + 1)) == NULL)
    return -ENOMEM;

  strncpy(p, &buf[start], strlen(&buf[start]) + 1);

  *pp = p;

  return 0;
}

static int
resolve(const char *path, struct ExecContext *ctx)
{
  struct Connection *file;
  char *p = (char *) path;

  for (;;) {
    int r;
    char *interpreter;

    if ((r = fs_open(p, O_RDWR, 0, &file)) < 0)
      return r;

    if ((r = resolve_file(file, p, ctx, &interpreter)) < 0) {
      fs_close(file);
      return r;
    }

    if (interpreter == NULL)
      break;

    if (p != path)
      k_free(p);

    p = interpreter;

    fs_close(file);
  }

  if (p != path)
    k_free(p);

  ctx->file = file;

  return 0;
}

// static int
// vm_space_load_chunk(void *arg, void *kva, size_t n)
// {
//   struct Connection *connection = (struct Connection *) arg;
//   return connection_read(connection, (uintptr_t) kva, n);
// }

// static int
// vm_space_load_file(void *pgtab, void *va, struct Connection *file, size_t n, off_t off)
// {
//   connection_seek(file, off, SEEK_SET);
//   return vm_user_iterate(pgtab, (uintptr_t) va, n, vm_space_load_chunk, file, 0);
// }

static int
load_elf(struct ExecContext *ctx, const char *path)
{
  Elf32_Ehdr elf;
  Elf32_Phdr ph;
  int r;
  off_t off;
  uintptr_t a;

  if ((r = connection_seek(ctx->file, 0, SEEK_SET)) < 0)
    return r;

  if ((r = connection_read(ctx->file, (uintptr_t) &elf, sizeof(elf))) != sizeof(elf))
    return -EINVAL;

  if (memcmp(elf.ident, "\x7f""ELF", 4) != 0)
    return -EINVAL;

  off = elf.phoff;
  while ((size_t) off < elf.phoff + elf.phnum * sizeof(ph)) {
    k_tick_t time;

    if ((r = connection_seek(ctx->file, off, SEEK_SET)) < 0)
      return r;

    if ((r = connection_read(ctx->file, (uintptr_t) &ph, sizeof(ph))) != sizeof(ph))
      return r;

    off += sizeof(ph);

    if (ph.type != PT_LOAD)
      continue;

    if (ph.filesz > ph.memsz)
      return -EINVAL;

    if ((ph.vaddr >= VIRT_KERNEL_BASE) || (ph.vaddr + ph.memsz > VIRT_KERNEL_BASE)) {
      return -EINVAL;
    }

    a = vm_space_map(ctx->vm, ph.vaddr, ph.memsz,
                    PROT_READ | PROT_WRITE | PROT_EXEC | VM_USER);
    if (a != ph.vaddr) {
      return (int) a;
    }

    vm_load(ctx->vm->pgtab);

    if ((r = connection_seek(ctx->file, ph.offset, SEEK_SET)) < 0)
      return r;

    time = k_tick_get();

    if ((r = connection_read(ctx->file, (uintptr_t) ph.vaddr, ph.filesz)) < 0)
      return r;

    if (k_tick_get() - time > 5) {
      cprintf("\x1b[32m[k] exec %s - %d\x1b[0m\n", path, k_tick_get() - time);
    }

    if (ph.memsz > ph.filesz) {
      memset((uint8_t *) ph.vaddr + ph.filesz, 0, ph.memsz - ph.filesz);
    }
  }

  ctx->entry_va = elf.entry;

  return 0;
}

static void
sys_free_args(char **args)
{
  k_free(args);
}

static int
copy_in_args(uintptr_t va, char ***store, char *buf)
{
  struct VMSpace *vm = process_current()->vm;
  char **args;
  size_t buf_space = ARG_MAX;
  size_t total_len;
  int r;

  if ((args = (char **) k_malloc(sizeof(char *) * (VEC_MAX + 1))) == NULL)
    return -ENOMEM;

  for (size_t i = 0; i < 512; i++) {
    total_len += sizeof(uintptr_t);
    if (total_len > ARG_MAX)
      return -E2BIG;

    uintptr_t str_va;

    if ((r = vm_space_copy_in(vm, &str_va, va + (sizeof(char *)*i),
                        sizeof str_va)) < 0) {
      sys_free_args(args);
      return r;
    }

    if (str_va == 0) {
      args[i] = NULL;
      if (store) *store = args;
      return 0;
    }

    if ((r = vm_space_copy_in_string(vm, buf, str_va, buf_space)) < 0) {
      sys_free_args(args);
      return r;
    }

    args[i] = buf;

    total_len += strlen(args[i]) + 1;
    buf += strlen(args[i]) + 1;
    buf_space -= strlen(args[i]) + 1;

    if (total_len > ARG_MAX) {
      sys_free_args(args);
      return -E2BIG;
    }
  }

  return -E2BIG;
}

int
process_exec(const char *path, uintptr_t argv_va, uintptr_t envp_va)
{
  struct Process *proc;
  struct VMSpace *old_vm;
  int r;
  struct ExecContext ctx;
  struct Thread *main_thread;

  char **argv, **envp;
  char *argv_buf, *envp_buf;

  k_tick_t time;

  if ((argv_buf = (char *) k_malloc(ARG_MAX)) == NULL)
    k_panic("out of memory");
  if ((envp_buf = (char *) k_malloc(ARG_MAX)) == NULL)
    k_panic("out of memory");

  if ((ctx.argv = k_malloc((sizeof ctx.argv[0]) * VEC_MAX + 1)) == NULL)
    k_panic("out of memory");
  if ((ctx.envp = k_malloc((sizeof ctx.envp[0]) * VEC_MAX + 1)) == NULL)
    k_panic("out of memory");

  if ((ctx.vm = vm_space_create()) == NULL) {
    r = -ENOMEM;
    goto out1;
  }

  if ((r = copy_in_args(argv_va, &argv, argv_buf)) != 0)
    goto out2;
  
  if ((r = copy_in_args(envp_va, &envp, envp_buf)) != 0)
    goto out3;

  if ((r = user_stack_init(argv, envp, &ctx)) != 0)
    goto out4;

  if ((r = resolve(path, &ctx)) != 0)
    goto out4;

  if ((r = user_stack_finalize(&ctx)) != 0)
    goto out5;

  

  proc = process_current();

  process_lock();

  old_vm = proc->vm;
  proc->vm = ctx.vm;

  vm_load(ctx.vm->pgtab);

  process_unlock();

  if ((r = load_elf(&ctx, path)) != 0)
    goto out5;

  fs_close(ctx.file);

  sys_free_args(envp);
  sys_free_args(argv);

  k_assert(!k_list_is_empty(&proc->threads));
  main_thread = K_CONTAINER_OF(proc->threads.next, struct Thread, process_link);

  fd_close_on_exec(proc);

  strncpy(proc->name, path, 63);

  process_lock();

  signal_reset(proc);

  process_unlock();

  vm_space_destroy(old_vm);

  k_free(envp_buf);
  k_free(argv_buf);
  k_free(ctx.envp);
  k_free(ctx.argv);

  return arch_trap_frame_init(main_thread, ctx.entry_va, ctx.argc,
                              ctx.argv_va, 
                              ctx.env_va,
                              ctx.sp_va);

out5:
  process_lock();
  proc->vm = old_vm;
  vm_load(proc->vm->pgtab);
  process_unlock();

  fs_close(ctx.file);
out4:
  sys_free_args(envp);
out3:
  sys_free_args(argv);
out2:
  vm_space_destroy(ctx.vm);
out1:
  k_free(envp_buf);
  k_free(argv_buf);
  k_free(ctx.envp);
  k_free(ctx.argv);
  return r;
}
