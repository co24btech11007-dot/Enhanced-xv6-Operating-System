#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define NPROC 2
#define SYSCALL_ROUNDS 2000

// Many syscalls, minimal CPU — deltaS >> deltaT prevents demotion
static void syscall_work(void)
{
    for(int i = 0; i < SYSCALL_ROUNDS; i++){
        getpid();
        getsyscount();
        getlevel();
        uptime();
    }
}

int main(void)
{
    printf("\tSYSCALL-HEAVY (INTERACTIVE) TEST\n");
    printf("Spawning %d syscall-heavy processes (one at a time)\n", NPROC);
    printf("All processes start at Level 0 (highest priority)\n\n");

    for(int i = 0; i < NPROC; i++){
        int pid = fork();
        if(pid < 0){
            printf("fork failed\n");
            exit(1);
        }
        if(pid == 0){
            int initial_level = getlevel();

            syscall_work();

            struct mlfqinfo info;
            getmlfqinfo(getpid(), &info);
            printf("PID %d finished\n", getpid());
            printf("  initial_level : %d\n", initial_level);
            printf("  final_level   : %d\n", info.level);
            printf("  ticks         : [%d, %d, %d, %d]\n",info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3]);
            printf("  scheduled     : %d\n", info.times_scheduled);
            printf("  syscalls      : %d\n", info.total_syscalls);
            if(info.level <= 1)
                printf("  RESULT: PASS - stayed at level %d (SC-aware rule worked)\n", info.level);
            else
                printf("  RESULT: FAIL - unexpectedly demoted to level %d\n", info.level);
            printf("\n");
            exit(0);
        }
        // Parent waits for this child before spawning next
        int wstatus;
        wait(&wstatus);
    }

    printf("\tSYSCALL-HEAVY TEST DONE\n");
    exit(0);
}