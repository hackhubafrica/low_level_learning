#include <stdio.h>
#include <stdlib.h>

int main(void) {
	int myarray[] = {1,2,3,4};

	printf("%p\n", (void *)myarray);
	return 0;
}