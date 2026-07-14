#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

static void
print_info(const char *tag, int pid)
{
  struct mlfqinfo info;
  if(getmlfqinfo(pid, &info) < 0){
    printf("%s pid=%d: getmlfqinfo failed\n", tag, pid);
    return;
  }
  printf("%s pid=%d level=%d sched=%d ticks=[%d %d %d %d] sys=%d\n",
         tag, pid, info.level, info.times_scheduled,
         info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3],
         info.total_syscalls);
}

static void
cpu_bound(void)
{
  // CPU-heavy workload
  for(int r=0; r<40; r++){
    for(volatile long j=0; j<80000000L; j++);

    if(r%10==0)
      pause(1);  // uncomment if you want CPU to become RUNNABLE often
  }
  exit(0);
}

static void
syscall_heavy(void)
{
  // syscall-heavy: should stay near level 0
  for(int r=0; r<60; r++){
    for(int k=0; k<30000; k++){
      getpid();
    }
    pause(1);
  }
  exit(0);
}

static void
mixed_workload(void)
{
  for(int r=0; r<60; r++){
    for(volatile long j=0; j<90000000L; j++);
    for(int k=0; k<1500; k++){
      getpid();
    }
    pause(1);
  }
  exit(0);
}

int
main(void)
{
  int pid_cpu = fork();
  if(pid_cpu == 0) cpu_bound();

  int pid_sc = fork();
  if(pid_sc == 0) syscall_heavy();

  int pid_mix = fork();
  if(pid_mix == 0) mixed_workload();

  // Phase A: a few coarse snapshots so CPU has time to demote
  for(int t = 0; t < 10; t++){
    pause(5);
    printf("uptime=%d\n", uptime());
    print_info("CPU", pid_cpu);
    print_info("SC ", pid_sc);
    print_info("MIX", pid_mix);
    printf("----\n");
  }

  // Phase B: dense prints around the NEXT boost boundary after Phase A
  int next_boost = ((uptime() / 128) + 1) * 128;

  // get close to the boundary
  while(uptime() < next_boost - 2){
    pause(1);
  }

  // dense prints across the boundary (will capture ...255,256,257...)
  for(int i = 0; i < 10; i++){
    pause(1);
    printf("uptime=%d\n", uptime());
    print_info("CPU", pid_cpu);
    print_info("SC ", pid_sc);
    print_info("MIX", pid_mix);
    printf("----\n");
  }

  wait(0);
  wait(0);
  wait(0);

  exit(0);
}