// PA3 Test 2: Swap-in test.
// Fills physical memory, then re-accesses evicted pages
// to verify swap-in correctness.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE 4096
// Allocate more pages than MAX_PHYS_FRAMES (50) to force eviction
// NPAGES must not exceed MAX_PHYS_FRAMES + SWAP_SLOTS (50+16=66)
#define NPAGES 60

int
main(void)
{
  int pid = getpid();
  printf("=== PA3 test_swap: pid=%d ===\n", pid);

  char *pages[NPAGES];

  // Allocate NPAGES separate 1-page regions
  for(int i = 0; i < NPAGES; i++){
    pages[i] = sbrklazy(PGSIZE);
    if(pages[i] == (char*)-1){
      printf("sbrklazy failed at i=%d\n", i);
      exit(1);
    }
  }

  // Write sentinel values — forces page faults and evictions
  for(int i = 0; i < NPAGES; i++){
    pages[i][0] = (char)(i + 1);
  }
  printf("Wrote sentinels to %d pages\n", NPAGES);

  struct vmstats st;
  if(getvmstats(pid, &st) == 0)
    printf("After writes: faults=%d evicted=%d swapped_out=%d resident=%d\n",
      st.page_faults, st.pages_evicted, st.pages_swapped_out, st.resident_pages);

  // Now re-read all pages — some will require swap-in
  int errors = 0;
  for(int i = 0; i < NPAGES; i++){
    if(pages[i][0] != (char)(i + 1)){
      printf("MISMATCH at page %d: got %d expected %d\n",
        i, (int)(unsigned char)pages[i][0], (i+1) & 0xFF);
      errors++;
    }
  }
  printf("Readback errors: %d\n", errors);

  if(getvmstats(pid, &st) == 0)
    printf("After reads:  faults=%d evicted=%d swapped_out=%d swapped_in=%d resident=%d\n",
      st.page_faults, st.pages_evicted,
      st.pages_swapped_out, st.pages_swapped_in,
      st.resident_pages);

  printf("test_swap: %s\n", errors == 0 ? "PASS" : "FAIL");
  exit(0);
}
