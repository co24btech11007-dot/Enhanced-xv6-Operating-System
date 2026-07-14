#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int main(){
  int pid=fork();

  if(pid==0){
    for(volatile int i=0;i<200000000;i++)
      ;
    exit(0);
  }
  else{
    printf("Number of currently alive children: %d\n", getnumchild());
    wait(0);
    printf("Number of children after wait: %d\n", getnumchild());
  }

  exit(0);
}
