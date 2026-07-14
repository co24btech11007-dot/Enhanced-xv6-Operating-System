#include "kernel/types.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  printf("=== Testing Part A ===\n\n");
  
  // Test hello()
  printf("Test 1: Calling hello()...\n");
  int result = hello();
  printf("hello() returned: %d\n\n", result);
  
  // Test getpid2()
  printf("Test 2: Calling getpid2()...\n");
  int pid1 = getpid();   // Old syscall
  int pid2 = getpid2();  // New syscall
  
  printf("getpid()  = %d\n", pid1);
  printf("getpid2() = %d\n", pid2);
  
  if(pid1 == pid2) {
    printf("SUCCESS: Both return same PID!\n");
  } else {
    printf("FAILED: PIDs don't match!\n");
  }
  
  exit(0);
}
