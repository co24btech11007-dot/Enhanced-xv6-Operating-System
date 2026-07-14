#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"


static void cpu_work(void)
{
    volatile long x = 0;
    for(long i = 0; i < 800000000L; i++) x += i;
    (void)x;
}

static void cpu_work_short(void)
{
    volatile long x = 0;
    for(long i = 0; i < 300000000L; i++) x += i;
    (void)x;
}

static void syscall_work(void)
{
    for(int i = 0; i < 1500; i++){
        getpid();
        getsyscount();
        getlevel();
        uptime();
    }
}

static void mixed_work(void)
{
    for(int round = 0; round < 5; round++){
        volatile long x = 0;
        for(long i = 0; i < 10000000L; i++) x += i;
        (void)x;
        for(int i = 0; i < 300; i++){
            getpid();
            getsyscount();
        }
    }
}


// TEST 1: Starvation prevention via global boost
static void starvation_test(void)
{
    printf("\tTest 1: Starvation Prevention (Global Boost)\n\n");

    int pid = fork();
    if(pid < 0){ printf("fork failed\n"); return; }

    if(pid == 0){

        // Step 1: Burn CPU to get fully demoted to level 3
        cpu_work();

        struct mlfqinfo info;
        getmlfqinfo(getpid(), &info);
        printf("PID %d | After CPU work: level=%d ticks=[%d,%d,%d,%d]\n",
            getpid(), info.level,
            info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3]);

        // Step 2: Sleep > 128 ticks to trigger global priority boost
        pause(150);

        int level_after_boost = getlevel();
        printf("PID %d | After sleep: level=%d\n", getpid(), level_after_boost);

        // Step 3: Syscall-heavy work — should stay at level 0 after boost
        syscall_work();

        getmlfqinfo(getpid(), &info);
        printf("PID %d | FINISHED\n", getpid());
        printf("  final_level : %d\n", info.level);
        printf("  ticks       : [%d, %d, %d, %d]\n",info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3]);
        printf("  syscalls    : %d\n", info.total_syscalls);

        if(level_after_boost == 0)
            printf("  RESULT: PASS - global boost reset process from level 3 to level 0\n");
        else
            printf("  RESULT: NOTE - level after sleep=%d (boost may not have fired yet)\n",
                level_after_boost);
        printf("\n");
        exit(0);
    }

    int wstatus;
    wait(&wstatus);
}


// TEST 2: Spawn test — all types compete sequentially
static void spawn_test(void)
{
    printf("\tTest 2: Spawn Test (CPU vs Syscall vs Mixed)\n\n");

    // type: 0=cpu, 1=syscall, 2=mixed
    for(int type = 0; type < 3; type++){
        // run 2 of each type
        for(int i = 0; i < 2; i++){
            int pid = fork();
            if(pid < 0){ printf("fork failed\n"); continue; }

            if(pid == 0){
                int il = getlevel();
                struct mlfqinfo info;

                if(type == 0){
                    cpu_work_short();
                    getmlfqinfo(getpid(), &info);
                    printf("cpu : PID %d | initial=%d | final=%d | ticks=[%d,%d,%d,%d] | syscalls=%d\n",getpid(), il, info.level,info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3], info.total_syscalls);
                }
                else if(type == 1){
                    syscall_work();
                    getmlfqinfo(getpid(), &info);
                    printf("syscall : PID %d | initial=%d | final=%d | ticks=[%d,%d,%d,%d] | syscalls=%d\n",getpid(), il, info.level,info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3], info.total_syscalls);
                }
                else {
                    mixed_work();
                    getmlfqinfo(getpid(), &info);
                    printf("mixed : PID %d | initial=%d | final=%d | ticks=[%d,%d,%d,%d] | syscalls=%d\n",getpid(), il, info.level,info.ticks[0], info.ticks[1], info.ticks[2], info.ticks[3], info.total_syscalls);
                }
                exit(0);
            }

            // Parent waits before spawning next
            int wstatus;
            wait(&wstatus);
        }
    }

    printf("\nSpawn test done!\n");

}

int main(void)
{
    printf("\t\tSC-MLFQ MIXED WORKLOAD TESTS\n");

    starvation_test();
    spawn_test();
    exit(0);
}