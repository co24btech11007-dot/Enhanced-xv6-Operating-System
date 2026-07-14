#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE 4096

// Helper to print stats cleanly
void show_stats(char *name) {
    struct vmstats st;
    if(getvmstats(getpid(), &st) < 0) {
        printf("Error getting stats\n");
        return;
    }
    printf("[%s] faults: %ld, evicted: %ld, swap_out: %ld, swap_in: %ld, resident: %ld\n",
           name, st.page_faults, st.pages_evicted, 
           st.pages_swapped_out, st.pages_swapped_in, st.resident_pages);
}

void test_integrity() {
    printf("\n--- Test 1: Limit Enforcement & Data Integrity ---\n");
    
    // Allocate 80 pages (forces evictions since limit is 64)
    char *mem = sbrk(80 * PGSIZE);
    
    // Write phase
    for(int i = 0; i < 80; i++) {
        mem[i * PGSIZE] = (char)i;
    }
        
    // Read and verify phase
    int errors = 0;
    for(int i = 0; i < 80; i++) {
        if(mem[i * PGSIZE] != (char)i) {
            errors++;
        }
    }
    
    if(errors > 0) printf("FAIL: Found %d data errors\n", errors);
    else printf("SUCCESS: Data integrity verified\n");
    
    show_stats("Test 1 Main");
}

void test_priority() {
    printf("\n--- Test 2: Scheduler-Aware Eviction ---\n");
    
    int pid_high = fork();
    if(pid_high == 0) {
        char *mem = sbrk(60 * PGSIZE);
        for(int i = 0; i < 60; i++) {
            mem[i * PGSIZE] = 'H';
            pause(1); // Yield frequently to stay at high priority (Level 0)
        }
        show_stats("High-Pri Child");
        exit(0);
    }

    int pid_low = fork();
    if(pid_low == 0) {
        // Spin loop to burn CPU and drop to lowest priority
        for(volatile int i = 0; i < 50000000; i++); 
        
        char *mem = sbrk(60 * PGSIZE);
        for(int i = 0; i < 60; i++) {
            mem[i * PGSIZE] = 'L';
        }
        
        // Pause to hold memory while the high-priority child runs
        pause(100); 
        show_stats("Low-Pri Child");
        exit(0);
    }

    wait(0);
    wait(0);
    printf("Test 2 Done.\n\n");
}

int main(void) {
    test_integrity();
    test_priority();
    exit(0);
}