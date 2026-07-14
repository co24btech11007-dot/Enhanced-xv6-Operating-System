#include "kernel/types.h"
#include "user/user.h"

int main(){
	int pid2=getpid2();
	printf("PID2 is: %d\n",pid2);
	exit(0);
}
