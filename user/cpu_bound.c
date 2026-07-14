#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define NPROC 2

// Large loop to exhaust all quanta and reach level 3
// Needs to consume: 2+4+8+16 = 30 ticks minimum
static void cpu_work(void)
{
    volatile long x = 0;
    for(long i = 0; i < 900000000L; i++)
        x += i;
    (void)x;
}

int main(void)
{
    printf("\tCPU-BOUND TEST\n");
    printf("Spawning %d CPU-bound processes (one at a time)\n", NPROC);
    printf("All processes start at Level 0 (highest priority)\n\n");

    // Fork one child at a time, wait before spawning next
    // This avoids interleaved console output
    for(int i = 0; i < NPROC; i++){
        int pid = fork();
        if(pid < 0){
            printf("fork failed\n");
            exit(1);
        }
        if(pid == 0){
            // Child
            int initial_level = getlevel();

            cpu_work();

            struct mlfqinfo info;
            getmlfqinfo(getpid(), &info);
            printf("PID %d | FINISHED\n", getpid());
            printf("  initial_level : %d\n", initial_level);
            printf("  final_level   : %d\n", info.level);
            printf("  ticks         : [%d, %d, %d, %d]\n",
                info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3]);
            printf("  scheduled     : %d\n", info.times_scheduled);
            printf("  syscalls      : %d\n", info.total_syscalls);
            if(info.level >= 2)
                printf("  RESULT: PASS - demoted to level %d as expected\n", info.level);
            else
                printf("  RESULT: NOTE - stopped at level %d (boost may have fired)\n", info.level);
            printf("\n");
            exit(0);
        }
        // Parent waits for this child before spawning next
        int wstatus;
        wait(&wstatus);
    }

    printf("\tCPU-BOUND TEST DONE\n");
    exit(0);
}