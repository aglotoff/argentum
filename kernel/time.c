#include <sys/types.h>
#include <errno.h>

#include <kernel/core/assert.h>
#include <kernel/core/semaphore.h>
#include <kernel/core/tick.h>
#include <kernel/core/timer.h>
#include <kernel/process.h>
#include <kernel/console.h>
#include <kernel/time.h>

static struct timespec realtime_offset;
static struct timespec monotonic;

static struct KSpinLock time_lock = K_SPINLOCK_INITIALIZER("time");

void
time_init(void)
{
  arch_time_init();

  if (k_cpu_id() == K_CPU_ID_MASTER) {
    realtime_offset.tv_sec = arch_get_time_seconds();
  }
}

// t = a + b
static inline void
time_sum(struct timespec *t, struct timespec *a, struct timespec *b)
{
  t->tv_sec = a->tv_sec + b->tv_sec;
  t->tv_nsec = a->tv_nsec + b->tv_nsec;

  if (t->tv_nsec >= NS_PER_SECOND) {
    t->tv_nsec -= NS_PER_SECOND;
    t->tv_sec++;
  }
}

// t = a - b
static inline void
time_diff(struct timespec *t, struct timespec *a, struct timespec *b)
{
  t->tv_sec = a->tv_sec - b->tv_sec;
  t->tv_nsec = a->tv_nsec - b->tv_nsec;

  if (t->tv_nsec < 0) {
    t->tv_nsec += NS_PER_SECOND;
    t->tv_sec--;
  }
}

static void
time_get_realtime(struct timespec *t)
{
  k_spinlock_acquire(&time_lock);

  time_sum(t, &monotonic, &realtime_offset);

  k_spinlock_release(&time_lock);
}

static void
time_get_monotonic(struct timespec *t)
{
  k_spinlock_acquire(&time_lock);

  t->tv_sec = monotonic.tv_sec;
  t->tv_nsec = monotonic.tv_nsec;
  
  k_spinlock_release(&time_lock);
}

time_t
time_get_seconds(void)
{
  struct timespec wall_time;

  time_get_realtime(&wall_time);
  return wall_time.tv_sec;
}

static void
time_monotonic_tick(void)
{
  k_spinlock_acquire(&time_lock);

  // TODO: maybe use more reliable source (TSC, HPET, ACPI Timer, etc)
  monotonic.tv_nsec += NS_PER_TICK;

  if (monotonic.tv_nsec >= NS_PER_SECOND) {
    monotonic.tv_nsec -= NS_PER_SECOND;
    monotonic.tv_sec++;
  }

  k_spinlock_release(&time_lock);
}

void
time_tick(void)
{
  if (k_cpu_id() == K_CPU_ID_MASTER) {
    time_monotonic_tick();
  }

  k_tick();
}

int
time_get(clockid_t clock_id, struct timespec *tp)
{
  k_assert(tp != NULL);

  switch (clock_id) {
  case CLOCK_REALTIME:
    time_get_realtime(tp);
    return 0;
  case CLOCK_MONOTONIC:
    time_get_monotonic(tp);
    return 0;
  default:
    return -EINVAL;
  }
}

int
time_nanosleep(struct timespec *rqtp, struct timespec *rmtp)
{
  k_tick_t req_ticks;
  struct timespec t1;
  int r;

  k_assert(rqtp != NULL);

  if ((rqtp->tv_sec < 0) ||
      (rqtp->tv_nsec < 0) ||
      (rqtp->tv_nsec >= NS_PER_SECOND))
    return -EINVAL;

  req_ticks = timespec2ticks(rqtp);

  if (req_ticks == 0)
    return 0;
  
  if (rmtp != NULL) {
    time_get_monotonic(&t1);
    time_sum(&t1, &t1, rqtp);
  }
  
  r = k_task_sleep(req_ticks);

  if ((r == -EINTR) && (rmtp != NULL)) {
    struct timespec t2;

    time_get_monotonic(&t2);
    time_diff(rmtp, &t1, &t2);

    if (rmtp->tv_sec < 0) {
      rmtp->tv_sec = 0;
      rmtp->tv_nsec = 0;
    }
  }

  return r == -ETIMEDOUT ? 0 : r;
}

int
timer_irq(int, void *, struct Thread *my_thread)
{
  if (my_thread != NULL) {
    if (arch_trap_is_user(my_thread->tf)) {
      process_update_times(my_thread, 1, 0);
    } else {
      process_update_times(my_thread, 0, 1);
    }
  }

  time_tick();

  return 1;
}
