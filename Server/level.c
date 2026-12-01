#include <stdio.h>
#include "level.h"


level::level(int _A0, int _A1){
/*
Makes access to physical memory space
Need to define the DAC cable select channel
Also need to define LDAC, CLK, SDI, CLR and SYNC pins
*/
	printf("Initializing AD5754...\n");
	
	A0 = _A0;
	A1 = _A1;
	printf("A0 = %i, A1 = %i\n", A0, A1);
	
	if(map_peripheral(&gpio) == -1){
		printf("Failed to map the physical GPIO registers into the virtual memory space.\n");
//		return -1;
	}
	INP_GPIO(A0);
	OUT_GPIO(A0);

	INP_GPIO(A1);
	OUT_GPIO(A1);

}

level::~level(void){
	unmap_peripheral(&gpio);
}

int level::setLevel(int a1, int a0){
	if(a0 == LOW) GPIO_CLR = 1 << A0;
	if(a0 == HIGH) GPIO_SET = 1 << A0;
	if(a1 == LOW) GPIO_CLR = 1 << A1;
	if(a1 == HIGH) GPIO_SET = 1 << A1;

return 0;
}

int level::getLevel(){
	int level = 0;
	int a0 = (GPIO_READ(A0))/(1<<A0);
	int a1 = (GPIO_READ(A1))/(1<<A1);
		
	if(a0 == HIGH) level += 1;

	if(a1 == HIGH) level += 2;
		
	return level;
}
