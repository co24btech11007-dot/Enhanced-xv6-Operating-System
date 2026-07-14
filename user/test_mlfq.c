#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

static void
print_info(const char *tag)
{
  struct mlfqinfo info;
  int pid = getpid();

  if(getmlfqinfo(pid, &info) < 0){
    printf("%s: getmlfqinfo failed\n", tag);
    return;
  }

  printf("%s: pid=%d level=%d sched=%d ticks=[%d %d %d %d] sys=%d\n",
         tag, pid, info.level, info.times_scheduled,
         info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3],
         info.total_syscalls);
}

int
main(void)
{
  printf("Initial getlevel(): %d\n", getlevel());
  print_info("START");

  for(int i = 0; i < 6; i++){
    // CPU burst
    for(volatile long j = 0; j < 600000000; j++);

    printf("Loop %d getlevel(): %d\n", i, getlevel());
    print_info("INFO");
  }

  print_info("END");
  exit(0);
}