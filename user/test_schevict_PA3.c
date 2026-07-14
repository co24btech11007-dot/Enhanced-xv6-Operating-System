// PA3 Test 3: Scheduler-aware eviction test.
//
// Strategy:
//   hi-prio child: issues many syscalls interleaved with page allocation
//                  to stay at MLFQ level 0 throughout.
//   lo-prio child: burns CPU in tight loops (no syscalls) across multiple
//                  quanta to get demoted to level 2-3, THEN allocates pages.
//
// With different MLFQ levels, the Clock eviction algorithm prefers
// evicting pages from the lower-priority (higher level) process.
// So lo-prio child should report more pages_evicted than hi-prio child.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE   4096
#define NPAGES   60      // more than MAX_PHYS_FRAMES (50) to force eviction

// Volatile sink prevents compiler from optimising away the CPU burn loop
static volatile int sink;

// Burn CPU for enough timer ticks to trigger MLFQ demotion.
// No syscalls inside -> deltaS=0 each quantum -> demoted every quantum.
// Quantums: level0=2 ticks, level1=4 ticks, level2=8 ticks.
static void
burn_cpu(void)
{
  for(int i = 0; i < 600000; i++){
    sink = i * 3 + sink;
  }
}

static void
run_hi_prio(void)
{
  int pid = getpid();

  // Interleave syscalls WITH every page allocation so the scheduler
  // sees syscall-rich behaviour -> stays at level 0.
  for(int i = 0; i < NPAGES; i++){
    getpid(); getpid(); getpid(); // syscalls keep deltaS >= deltaT
    char *p = sbrklazy(PGSIZE);
    if(p == (char*)-1) break;
    p[0] = (char)i;
    getpid(); getpid();
  }

  struct vmstats st;
  getvmstats(pid, &st);
  printf("[hi-prio pid=%d level=%d] faults=%d evicted=%d swapped_out=%d resident=%d\n",
    pid, getlevel(),
    st.page_faults, st.pages_evicted,
    st.pages_swapped_out, st.resident_pages);
  exit(0);
}

static void
run_lo_prio(void)
{
  int pid = getpid();

  // Phase 1: burn CPU to get demoted BEFORE competing for frames.
  // Each burn_cpu() call runs for several timer quanta without syscalls,
  // triggering demotion each time. After 3 calls we reach level 3.
  burn_cpu();
  burn_cpu();
  burn_cpu();

  // Phase 2: allocate pages at low priority — loses eviction contests
  for(int i = 0; i < NPAGES; i++){
    char *p = sbrklazy(PGSIZE);
    if(p == (char*)-1) break;
    p[0] = (char)i;
  }

  struct vmstats st;
  getvmstats(pid, &st);
  printf("[lo-prio pid=%d level=%d] faults=%d evicted=%d swapped_out=%d resident=%d\n",
    pid, getlevel(),
    st.page_faults, st.pages_evicted,
    st.pages_swapped_out, st.resident_pages);
  exit(0);
}

int
main(void)
{
  printf("=== PA3 test_schevict ===\n");
  printf("hi-prio: syscall-bound (stays level 0)\n");
  printf("lo-prio: CPU-bound (demoted to level 2-3 before allocating)\n");
  printf("Expected: lo-prio evicted >= hi-prio evicted\n\n");

  // Fork lo-prio first so it starts burning CPU (getting demoted)
  // while hi-prio hasn't even started allocating yet.
  int lo = fork();
  if(lo == 0) run_lo_prio();

  // Brief pause so lo-prio gets ahead in demotion
  pause(3);

  int hi = fork();
  if(hi == 0) run_hi_prio();

  int s1, s2;
  wait(&s1);
  wait(&s2);

  printf("\nBoth children done.\n");
  printf("lo-prio evicted >= hi-prio evicted => scheduler-aware eviction WORKING\n");
  exit(0);
}
