#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int main() {
    struct vmstats stats;
    int pid = getpid();

    printf("Starting VM Stress Test...\n");

    // Since our limit is 128 frames, 200 pages should trigger it
    char *p = sbrk(200 * 4096); 
    if(p == (char*)-1){
        printf("sbrk failed\n");
        exit(1);
    }

    // Touch the pages to trigger faults
    for(int i = 0; i < 200; i++) {
        p[i * 4096] = 'A';
    }

    if(getvmstats(pid, &stats) == 0) {
        printf("Stats: Faults=%ld, Evicted=%ld, SwappedIn=%ld, Resident=%ld\n",
         stats.page_faults, 
         stats.pages_evicted, 
         stats.pages_swapped_in, 
         stats.resident_pages);
    }

    exit(0);
}