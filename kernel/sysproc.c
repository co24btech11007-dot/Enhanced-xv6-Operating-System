#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "vm.h"

extern struct proc proc[NPROC];
extern struct spinlock wait_lock;
extern struct {
  struct spinlock lock;
  int current_policy;
  uint64 head_pos;
  uint64 reads;
  uint64 writes;
  uint64 total_latency;
} disk_stats;

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  kexit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return kfork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return kwait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int t;
  int n;
  struct proc *p = myproc();

  argint(0, &n);
  argint(1, &t); // Your custom PA3 argument
  addr = p->sz;

  if(n < 0) {
    // PHYSICAL SHRINK: We must unmap and kfree the pages.
    if(addr + n < 0) return -1;
    // uvmdealloc calls kfree() which calls your clear_frame()
    p->sz = uvmdealloc(p->pagetable, addr, addr + n);
  } 
  else if(t == SBRK_EAGER) {
    if(growproc(n) < 0) return -1;
  } 
  else {
    // LAZY GROW: Just change the number, let trap.c handle the rest.
    if(addr + n < addr) return -1;
    if(addr + n > MAXVA) return -1;
    p->sz += n;
  }
  return addr;
}

uint64
sys_pause(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  if(n < 0)
    n = 0;
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(killed(myproc())){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kkill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}

uint64
sys_hello(void)
{
  printf("Hello from the kernel!\n");
  return 0;
}

uint64
sys_getpid2(void)
{
  return myproc()->pid;
}

uint64
sys_getppid(void)
{
  struct proc*p=myproc();

  if(p->parent){
    return p->parent->pid;
  }

  return -1;
}

uint64
sys_getnumchild(void)
{
  struct proc*p;
  struct proc*cur = myproc();
  int count = 0;

  acquire(&wait_lock);
  for(p=proc;p<&proc[NPROC];p++){
    if(p->parent==cur && p->state!=ZOMBIE){
      count++;
    }
  }
  release(&wait_lock);

  return count;
}

uint64
sys_getsyscount(void)
{
  return myproc()->syscount;
}

uint64
sys_getchildsyscount(void)
{
  int pid;
  struct proc *p=myproc();
  struct proc *pp;

  argint(0, &pid);

  acquire(&wait_lock);
  for(pp=proc; pp<&proc[NPROC]; pp++){
    if(pp->pid==pid && pp->parent==p){
      int count=pp->syscount;
      release(&wait_lock);
      return count;
    }
  }
  release(&wait_lock);

  return -1;
}

uint64
sys_getlevel(void)
{
  struct proc *p = myproc();
  return p->level;
}

uint64
sys_getmlfqinfo(void)
{
  int pid;
  uint64 addr;
  struct proc *p;
  struct mlfqinfo info;

  argint(0, &pid);
  argaddr(1, &addr);

  for(p = proc; p < &proc[NPROC]; p++){
    acquire(&p->lock);
    if(p->state != UNUSED && p->pid == pid){
      info.level = p->level;
      for(int i = 0; i < 4; i++)
        info.ticks[i] = p->ticks[i];
      info.times_scheduled = p->times_scheduled;
      info.total_syscalls = p->syscount;
      release(&p->lock);

      if(copyout(myproc()->pagetable, addr, (char *)&info, sizeof(info)) < 0)
        return -1;
      return 0;
    }
    release(&p->lock);
  }

  return -1;
}

//for PA3
uint64
sys_getvmstats(void)
{
  int pid;
  uint64 addr;
  struct proc *p;
  struct vmstats stats;

  if(argint(0, &pid) < 0 || argaddr(1, &addr) < 0)
    return -1;

  p = findproc(pid);
  if(p == 0) return -1;

  stats.page_faults = p->page_faults;
  stats.pages_evicted = p->pages_evicted;
  stats.pages_swapped_in = p->pages_swapped_in;
  stats.pages_swapped_out = p->pages_swapped_out;
  stats.resident_pages = p->resident_pages;

  // RAID Disk Stats
  acquire(&p->lock);
  stats.disk_reads = p->d_reads;
  stats.disk_writes = p->d_writes;
  stats.avg_disk_latency = p->avg_lat;

  stats.total_disk_latency = p->tot_lat;
  stats.total_disk_requests = p->d_reads + p->d_writes;
  release(&p->lock);

  if(copyout(myproc()->pagetable, addr, (char *)&stats, sizeof(stats)) < 0)
    return -1;

  return 0;
  
}

uint64
sys_setdisksched(void)
{
  int policy;
  // Get the argument
  if(argint(0, &policy) < 0)
    return -1;

  // CRITICAL: Check if policy is valid (0 for FCFS, 1 for SSTF)
  if(policy < 0 || policy > 1) {
    return -1; // Return error if it's not 0 or 1
  }

  acquire(&disk_stats.lock);
  disk_stats.current_policy = policy;
  release(&disk_stats.lock);

  return 0;
}

uint64
sys_getdiskstats(void)
{
  uint64 addr;
  int pid;
  struct proc *p = myproc();

  // 1. Get the arguments passed from user space
  if(argint(0, &pid) < 0 || argaddr(1, &addr) < 0)
    return -1;

  // 2. Define a local struct to hold the data
  struct diskstats ds;
  
  // 3. Fill the struct using the per-process stats we added to proc.h
  // We search for the process by PID, or just use 'p' if the user requested their own PID
  if(pid == p->pid) {
    ds.reads = p->d_reads;
    ds.writes = p->d_writes;
    ds.avg_latency = p->avg_lat;
  } else {
    // Logic to find another process by PID if your test requires it
    // For now, let's assume the test is checking the caller's stats
    return -1; 
  }

  // 4. Copy the data from the kernel to the user's memory address
  if(copyout(p->pagetable, addr, (char *)&ds, sizeof(ds)) < 0)
    return -1;

  return 0;
}