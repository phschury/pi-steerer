#include "RPI.h"

int main(int argc, char *argv[]){

	if(map_peripheral(&gpio) == -1){
		printf("Failed to map the physical GPIO registers into the virtual memory space.\n");
//		return -1;
	}

    int theGPIO = atoi(argv[1]);
    INP_GPIO(11); //BUSY
    INP_GPIO(12); //SDO
	INP_GPIO(theGPIO);
	OUT_GPIO(theGPIO);
    
    for(int i=0; i<1000; i++){
        GPIO_SET = 1 << theGPIO;
        sleep(2);
        GPIO_CLR = 1 << theGPIO;
        sleep(2);
    }

    return 0;
}