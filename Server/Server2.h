//network includes
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>

//standard includes
#include "iostream"
#include <stdio.h>
#include <fstream>
#include <time.h>
#include <math.h>
#include <stdlib.h>

// IC includes
#include "AD5754.c"
#include "LTC1856.c"
#include "xml.hpp"
#include "GPIO.h"

#define BUFSIZE 8192

// network variables
	static const int MAXPENDING = 10; // Maximum connection requests
	int servSock;
	int listenfd;
	int connfd;
	int numberOfDACs;
//	const int numberOfDACs = 1;

//DAC variables	
	int16_t ADC[8];
	uint8_t levelState[3]; //values can be 0, 1, 2, 3

	AD5754 myDAC;
	LTC1856 myADC;
    GPIO myGPIO;
	float **scale;
	float **offset;
	float **DAC;
//	float scale[numberOfDACs][4];
//	float offset[numberOfDACs][4];
//	float DAC[numberOfDACs][4];


//Configuration
	xml myXML("/home/pi/logfiles/DAC.xml");
	
	void setDAC(AD5754& aDAC);
	void getADC(LTC1856& aADC);
	void calDAC(int nDAC, int ch);
