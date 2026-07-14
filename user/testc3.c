#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int
main(void)
{
  int fds1[2], fds2[2];
  pipe(fds1);
  pipe(fds2);

  // Child 1
  int pid1= fork();
  if(pid1==0){
    close(fds1[0]);
    // int a=getpid();
    // printf("%d\n",a);             
    // int b=getpid();
    // printf("%d\n",b);              
    write(fds1[1],"A",1);
    close(fds1[1]);        
    exit(0);               
  }

  // Child 2
  int pid2 = fork();
  if(pid2 == 0){
    close(fds2[0]);
    getpid();              
    write(fds2[1], "B", 1);
    close(fds2[1]);        
    exit(0);               
  }

  // Parent
  char buf;
  close(fds1[1]);
  close(fds2[1]);

  // synchronize with both children
  read(fds1[0],&buf,1);
  read(fds2[0],&buf,1);
  close(fds1[0]);
  close(fds2[0]);

  // Normal execution cases
  printf("Child 1 syscall count: %d\n",getchildsyscount(pid1));
  printf("Child 2 syscall count: %d\n",getchildsyscount(pid2));

  // Edge case: invalid PID
  printf("Invalid PID test: %d\n",getchildsyscount(9999));

  // Reap children
  wait(0);
  wait(0);

  // Edge case: no children
  printf("After wait (no children): %d\n",getchildsyscount(pid1));

  exit(0);
}
