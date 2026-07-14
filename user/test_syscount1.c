#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int main(){
  int count=getsyscount();
  printf("The System call count is: %d\n",count);

  exit(0);
}
