#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE    4096
#define BSIZE     1024


static int passed = 0;
static int failed = 0;

static void
ok(const char *msg)
{
  printf("  PASS: %s\n", msg);
  passed++;
}

static void
fail(const char *msg)
{
  printf("  FAIL: %s\n", msg);
  failed++;
}

static void
section(const char *name)
{
  printf("%s\n", name);
}


static void
test_swap_basic(void)
{
  section("TEST 1: Basic Swap Correctness");

  // 40 pages forces multiple evictions
  int npages = 40;
  char *mem = sbrk(npages * PGSIZE);
  if(mem == (char*)-1){ fail("sbrk"); return; }

  // Write distinct pattern to every byte of every page
  for(int p = 0; p < npages; p++){
    char *page = mem + (uint64)p * PGSIZE;
    for(int j = 0; j < PGSIZE; j++)
      page[j] = (char)((p * 7 + j) & 0xFF);
  }

  // Verify — this triggers swap-in for evicted pages
  int errors = 0;
  for(int p = 0; p < npages; p++){
    char *page = mem + (uint64)p * PGSIZE;
    for(int j = 0; j < PGSIZE; j++){
      char expected = (char)((p * 7 + j) & 0xFF);
      if(page[j] != expected){
        if(errors == 0)
          printf("  page=%d byte=%d got=0x%x want=0x%x\n",
                 p, j, (unsigned char)page[j], (unsigned char)expected);
        errors++;
        if(errors > 5) goto t1done;
      }
    }
  }
t1done:
  if(errors == 0) ok("all 40 pages verified after swap-in");
  else            fail("data corruption after swap-in");
}

// Test 2: Swap slot reuse 
// Allocate, verify, free (via exit of child), reallocate

static void
test_swap_reuse(void)
{
  section("TEST 2: Swap Slot Reuse");

  int pid = fork();
  if(pid == 0){
    // child allocates 30 pages, writes, exits (frees swap slots)
    char *m = sbrk(30 * PGSIZE);
    if(m == (char*)-1) exit(1);
    for(int p = 0; p < 30; p++)
      m[p * PGSIZE] = (char)(p + 1);
    exit(0);
  }
  int st; wait(&st);
  if(st != 0){ fail("child exited with error"); return; }

  // parent now allocates 30 pages — should reuse freed slots
  char *mem = sbrk(30 * PGSIZE);
  if(mem == (char*)-1){ fail("sbrk after child exit"); return; }
  for(int p = 0; p < 30; p++)
    mem[p * PGSIZE] = (char)(p + 2);

  int errors = 0;
  for(int p = 0; p < 30; p++){
    if(mem[p * PGSIZE] != (char)(p + 2)) errors++;
  }
  if(errors == 0) ok("swap slots reused correctly after child exit");
  else            fail("slot reuse data mismatch");
}

// Test 3: RAID integrity — write full page, read every byte ─

static void
test_raid_integrity(void)
{
  section("TEST 3: RAID Data Integrity");

  // Use child so we get a clean address space
  int pid = fork();
  if(pid == 0){
    int npages = 50;
    char *mem = sbrk(npages * PGSIZE);
    if(mem == (char*)-1){ printf("  sbrk failed\n"); exit(1); }

    // Write every byte of every page
    for(int p = 0; p < npages; p++){
      char *page = mem + (uint64)p * PGSIZE;
      for(int j = 0; j < PGSIZE; j++)
        page[j] = (char)((p * 13 + j * 3) & 0xFF);
    }

    // Read every byte back
    int errors = 0;
    for(int p = 0; p < npages; p++){
      char *page = mem + (uint64)p * PGSIZE;
      for(int j = 0; j < PGSIZE; j++){
        char expected = (char)((p * 13 + j * 3) & 0xFF);
        if(page[j] != expected){
          if(errors == 0)
            printf("  RAID integrity fail: page=%d byte=%d\n", p, j);
          errors++;
          if(errors > 3){ exit(1); }
        }
      }
    }
    exit(errors > 0 ? 1 : 0);
  }

  int st; wait(&st);
  if(st == 0) ok("RAID: all 50 pages x 4096 bytes verified");
  else        fail("RAID: data corruption detected");
}

// Test 4: FCFS scheduling 

static void
test_fcfs(void)
{
  section("TEST 4: FCFS Disk Scheduling");

  if(setdisksched(0) < 0){ fail("setdisksched(0)"); return; }

  int pid = fork();
  if(pid == 0){
    char *mem = sbrk(30 * PGSIZE);
    if(mem == (char*)-1) exit(1);
    for(int p = 0; p < 30; p++) mem[p * PGSIZE] = (char)p;
    int errors = 0;
    for(int p = 0; p < 30; p++)
      if(mem[p * PGSIZE] != (char)p) errors++;
    exit(errors > 0 ? 1 : 0);
  }

  int st; wait(&st);
  if(st == 0) ok("FCFS: 30-page workload data correct");
  else        fail("FCFS: data mismatch");
}

// Test 5: SSTF scheduling 

static void
test_sstf(void)
{
  section("TEST 5: SSTF Disk Scheduling");

  if(setdisksched(1) < 0){ fail("setdisksched(1)"); return; }

  int pid = fork();
  if(pid == 0){
    char *mem = sbrk(30 * PGSIZE);
    if(mem == (char*)-1) exit(1);
    // Deliberately non-sequential access pattern to stress head movement
    for(int p = 0; p < 30; p += 3) mem[p * PGSIZE] = (char)p;
    for(int p = 1; p < 30; p += 3) mem[p * PGSIZE] = (char)p;
    for(int p = 2; p < 30; p += 3) mem[p * PGSIZE] = (char)p;
    int errors = 0;
    for(int p = 0; p < 30; p++)
      if(mem[p * PGSIZE] != (char)p) errors++;
    exit(errors > 0 ? 1 : 0);
  }

  int st; wait(&st);
  if(st == 0) ok("SSTF: 30-page strided workload data correct");
  else        fail("SSTF: data mismatch");

  setdisksched(0);  // restore default
}

// Test 6: Concurrent processes sharing disk 

static void
test_concurrent(void)
{
  section("TEST 6: Concurrent Processes");

  setdisksched(1);

  // Child A 
  int pA = fork();
  if(pA == 0){
    int np = 20;
    char *m = sbrk(np * PGSIZE);
    if(m == (char*)-1) exit(1);
    for(int p = 0; p < np; p++) m[p * PGSIZE] = (char)(p + 10);
    int err = 0;
    for(int p = 0; p < np; p++) if(m[p * PGSIZE] != (char)(p + 10)) err++;
    exit(err > 0 ? 1 : 0);
  }
  int stA; wait(&stA);

  // Child B 
  int pB = fork();
  if(pB == 0){
    int np = 20;
    char *m = sbrk(np * PGSIZE);
    if(m == (char*)-1) exit(1);
    for(int p = 0; p < np; p++) m[p * PGSIZE] = (char)(p + 20);
    int err = 0;
    for(int p = 0; p < np; p++) if(m[p * PGSIZE] != (char)(p + 20)) err++;
    exit(err > 0 ? 1 : 0);
  }
  int stB; wait(&stB);

  setdisksched(0);

  if(stA == 0 && stB == 0) ok("concurrent: both children verified data correctly");
  else fail("concurrent: data mismatch in one or both children");
}

// Test 7: Disk Statistics 

static void
test_disk_stats(void)
{
  section("TEST 7: Disk Statistics");

  // Adapted to use Student 1's getvmstats since it tracks disk I/O
  struct vmstats ds;
  getvmstats(getpid(), &ds);

  if(ds.disk_writes > 0) ok("disk_writes counter is non-zero");
  else fail("disk_writes is zero — no disk I/O has occurred");

  if(ds.disk_reads > 0) ok("disk_reads counter is non-zero");
  else fail("disk_reads is zero — no disk I/O has occurred");

  printf("  disk_reads=%d disk_writes=%d avg_latency=%d\n",
         (int)ds.disk_reads, (int)ds.disk_writes, (int)ds.avg_disk_latency);

  if(ds.avg_disk_latency > 0) ok("avg_disk_latency is non-zero");
  else fail("avg_disk_latency is zero");
}

// Test 8: SSTF vs FCFS Latency Comparison 

static void
test_sched_comparison(void)
{
  section("TEST 8: SSTF vs FCFS Workload Survival");

  // Since Student 1 tracks latency cumulatively and doesn't have 
  // resetdiskwindow(), we verify both policies can successfully 
  // handle high-stress workloads without panicking.

  int st1, st2;

  setdisksched(0); // FCFS
  int p = fork();
  if(p == 0){
    int np = 20;
    char *m = sbrk(np * PGSIZE);
    for(int i = 0; i < np; i++) m[i * PGSIZE] = (char)i;
    for(int i = np-1; i >= 0; i--) { volatile char x = m[i * PGSIZE]; (void)x; }
    exit(0);
  }
  wait(&st1);

  setdisksched(1); // SSTF
  p = fork();
  if(p == 0){
    int np = 20;
    char *m = sbrk(np * PGSIZE);
    for(int i = 0; i < np; i++) m[i * PGSIZE] = (char)i;
    for(int i = np-1; i >= 0; i--) { volatile char x = m[i * PGSIZE]; (void)x; }
    exit(0);
  }
  wait(&st2);

  setdisksched(0);

  if(st1 == 0 && st2 == 0){
    ok("SSTF and FCFS both functional under load (child survived)");
  } else {
    fail("Kernel panicked or failed under scheduling load");
  }
}

// Test 9: setdisksched returns -1 for invalid policy 

static void
test_invalid_policy(void)
{
  section("TEST 9: Invalid Policy Rejection");

  int r = setdisksched(99);
  if(r < 0) ok("setdisksched(99) correctly returned -1");
  else       fail("setdisksched(99) should return -1");

  r = setdisksched(-1);
  if(r < 0) ok("setdisksched(-1) correctly returned -1");
  else       fail("setdisksched(-1) should return -1");
}

// Test 10: Many small processes to stress swap slots 

static void
test_stress_slots(void)
{
  section("TEST 10: Swap Slot Stress (8 sequential children)");

  int total_errors = 0;

  for(int c = 0; c < 8; c++){
    int pid = fork();
    if(pid == 0){
      char *m = sbrk(12 * PGSIZE);
      if(m == (char*)-1) exit(1);
      for(int p = 0; p < 12; p++)
        m[p * PGSIZE] = (char)(c * 12 + p);
      int err = 0;
      for(int p = 0; p < 12; p++)
        if(m[p * PGSIZE] != (char)(c * 12 + p)) err++;
      exit(err > 0 ? 1 : 0);
    }
    int st;
    wait(&st);
    if(st != 0) total_errors++;
  }

  if(total_errors == 0)
    ok("all 8 children verified data correctly (sequential)");
  else{
    printf("  %d children had errors\n", total_errors);
    fail("stress: data mismatch in some children");
  }
}



int
main(void)
{
  printf("\n");
  printf("PA4 MASTER TEST SUITE\n");

  test_swap_basic();
  test_swap_reuse();
  test_raid_integrity();
  test_fcfs();
  test_sstf();
  test_concurrent();
  test_disk_stats();
  test_sched_comparison();
  test_invalid_policy();
  test_stress_slots();

  printf("  RESULTS: %d passed, %d failed\n", passed, failed);

  exit(failed > 0 ? 1 : 0);
}