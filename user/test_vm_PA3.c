// PA3 Test 1: Basic page fault and replacement test.
// Allocates a large region, accesses pages sequentially,
// then verifies values survive eviction.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define MB (1024*1024)
#define PGSIZE 4096

int
main(void)
{
  int pid = getpid();
  printf("=== PA3 test_vm: pid=%d ===\n", pid);

  // Allocate 256 KB lazily (fits within frame+swap budget: 50 frames + 16 swap slots)
  int n = 256 * 1024;
  char *base = sbrklazy(n);
  if(base == (char*)-1){
    printf("sbrklazy failed\n");
    exit(1);
  }
  printf("Allocated %d bytes at %p\n", n, base);

  // Write to every page — triggers page faults
  int npages = n / PGSIZE;
  for(int i = 0; i < npages; i++){
    base[i * PGSIZE] = (char)(i & 0xFF);
  }
  printf("Wrote to %d pages (page faults triggered)\n", npages);

  // Read back to verify correctness
  int errors = 0;
  for(int i = 0; i < npages; i++){
    if(base[i * PGSIZE] != (char)(i & 0xFF))
      errors++;
  }
  printf("Readback errors: %d\n", errors);

  // Get VM stats
  struct vmstats st;
  if(getvmstats(pid, &st) == 0){
    printf("page_faults=%d pages_evicted=%d swapped_out=%d swapped_in=%d resident=%d\n",
      st.page_faults, st.pages_evicted,
      st.pages_swapped_out, st.pages_swapped_in,
      st.resident_pages);
  } else {
    printf("getvmstats failed\n");
  }

  printf("test_vm: %s\n", errors == 0 ? "PASS" : "FAIL");
  exit(0);
}
