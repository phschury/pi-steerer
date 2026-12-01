#include "RPI.h"
#include <sys/types.h>
#include <stdint.h>

#define HIGH 1
#define LOW 0

//#define DELAY 100

class level{

        int A0, A1;

public:
        level(int, int); //A0, A1
        ~level();
        int setLevel(int, int); //set level
		int getLevel();			//readback level
};