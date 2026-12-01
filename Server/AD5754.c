#include <stdio.h>
#include "AD5754.h"


int *get_bits(int n, int bitswanted){
	int *bits = (int*)malloc(sizeof(int) * bitswanted);

	int k;
  	for(k=0; k<bitswanted; k++){
    	int mask =  1 << k;
    	int masked_n = n & mask;
    	int thebit = masked_n >> k;
    	bits[(bitswanted -1) - k] = thebit;
  	}
  return bits;
}

//check file existence
inline bool AD5754::f_exists (const std::string& name) {
  struct stat buffer;   
  return (stat (name.c_str(), &buffer) == 0); 
}

pugi::xml_node AD5754::add_DAC_GPIO_Node(pugi::xml_node aNode, int SYNC, int CLK, int SDI, int LDAC, int CLR){

    pugi::xml_node detail;
	detail = aNode.append_child("GPIO_Params");
    detail.append_child(pugi::node_pcdata).set_value("GPIO Detail");
    //add attributes to detail
    detail.append_attribute("SYNC") = SYNC;
    detail.append_attribute("CLK") = CLK;
    detail.append_attribute("SDI") = SDI;
    detail.append_attribute("LDAC") = LDAC;
    detail.append_attribute("CLR") = CLR;
    
    return detail;
}

pugi::xml_node AD5754::add_DAC_Info_Node(pugi::xml_node aNode, int NmrDACs){
    pugi::xml_node detail;
	detail = aNode.append_child("Number_of_DACs");
    detail.append_child(pugi::node_pcdata).set_value("Nmr_DACs");
    //add attributes to detail
    detail.append_attribute("Number") = NmrDACs;
    
    return detail;
}

pugi::xml_node AD5754::add_DAC_Poly_Node(pugi::xml_node aNode, int nDAC, int ch, float m, float b){ //linear for now

    pugi::xml_node detail;
	detail = aNode.append_child("DAC_Calibration_Params");
    detail.append_child(pugi::node_pcdata).set_value("DAC_Detail");
    //add attributes to detail
    detail.append_attribute("nDAC") = nDAC;    
    detail.append_attribute("channel") = ch;
    detail.append_attribute("m") = m;
    detail.append_attribute("b") = b;
    
    return detail;
}
		
AD5754::GPIO AD5754::get_gpio_from_xml(){
if(!suppress) printf("Getting GPIO info: ");
    pugi::xml_node tools = doc.child("root");

	GPIO theGPIO;
	for(pugi::xml_node tool = tools.child("GPIO_Params"); tool; tool = tool.next_sibling("GPIO_Params")){
 		theGPIO.SYNC = tool.attribute("SYNC").as_int();
 		theGPIO.CLK = tool.attribute("CLK").as_int();
 		theGPIO.SDI = tool.attribute("SDI").as_int();
 		theGPIO.LDAC = tool.attribute("LDAC").as_int();
  		theGPIO.CLR = tool.attribute("CLR").as_int();

		if(!suppress) printf("The GPIO are %i %i %i %i %i\n", theGPIO.SYNC, theGPIO.CLK, theGPIO.SDI, theGPIO.LDAC, theGPIO.CLR);
	}
	return theGPIO;
}
		
AD5754::calib AD5754::get_calib_from_xml(int nDAC, int ch){
	if(!suppress) printf("\n\nGetting calibration info for ch%i\n\n", ch);
    pugi::xml_node tools = doc.child("root");

	calib thisCalib;
	for(pugi::xml_node tool = tools.child("DAC_Calibration_Params"); tool; tool = tool.next_sibling("DAC_Calibration_Params")){
		bool ok = (tool.attribute("channel").as_int() == ch);
		ok = ok && (tool.attribute("nDAC").as_int() == nDAC);
 		if(ok){
 			thisCalib.m = tool.attribute("m").as_float();
 			thisCalib.b = tool.attribute("b").as_float();
		}
	}
	if(!suppress) printf("For ch%i of DAC%i, DAC_code = %0.5f*V +  %0.5f\n", ch, nDAC, thisCalib.m, thisCalib.b);

return thisCalib;
}

int AD5754::get_nmr_of_dacs_from_xml(){
if(!suppress) printf("Getting number of DACs: ");
    pugi::xml_node tools = doc.child("root");

	int nmr;
	for(pugi::xml_node tool = tools.child("Number_of_DACs"); tool; tool = tool.next_sibling("Number_of_DACs")){
 		nmr = tool.attribute("Number").as_int();

		if(!suppress) printf("There are %i DACs\n", nmr);
	}
return nmr;
}

void AD5754::set_nmr_of_dacs_from_xml(int newNumDAC){
    pugi::xml_node tools = doc.child("root");
    
    for(pugi::xml_node tool = tools.child("Number_of_DACs"); tool; tool = tool.next_sibling("Number_of_DACs")){
        tool.attribute("Number").set_value(newNumDAC);
    }
	NumberOfDACs = newNumDAC;
	doc.save_file(settingsXML);
    result = doc.load_file(settingsXML);

}

void AD5754::setGPIO(AD5754::GPIO newGPIO){
    bool old_suppress = suppress;
    suppress = false;
    if(!suppress) printf("Setting GPIO info: ");
    pugi::xml_node tools = doc.child("root");
    
    for(pugi::xml_node tool = tools.child("GPIO_Params"); tool; tool = tool.next_sibling("GPIO_Params")){
        tool.attribute("SYNC").set_value(newGPIO.SYNC);
        tool.attribute("CLK").set_value(newGPIO.CLK);
        tool.attribute("SDI").set_value(newGPIO.SDI);
        tool.attribute("LDAC").set_value(newGPIO.LDAC);
        tool.attribute("CLR").set_value(newGPIO.CLR);
    }
    myGPIO.SYNC = SYNC = newGPIO.SYNC;
    myGPIO.CLK = CLK = newGPIO.CLK;
    myGPIO.SDI = SDI = newGPIO.SDI;
    myGPIO.LDAC = LDAC = newGPIO.LDAC;
    myGPIO.CLR = CLR = newGPIO.CLR;

    if(!suppress) printf("The GPIO are %i %i %i %i %i\n", newGPIO.SYNC, newGPIO.CLK, newGPIO.SDI, newGPIO.LDAC, newGPIO.CLR);
    
    suppress = old_suppress;
    doc.save_file(settingsXML);
    result = doc.load_file(settingsXML);
}


AD5754::AD5754(void){
    suppress = true;
    
    printf("Info should be in %s\n", settingsXML);
	if(f_exists(settingsXML)){
		printf("The file %s exists! \n", settingsXML);
//		pugi::xml_parse_result result = doc.load_file(settingsXML);
        result = doc.load_file(settingsXML);
        myGPIO = get_gpio_from_xml();
		NumberOfDACs = get_nmr_of_dacs_from_xml();
		
		for(int ch=0;ch<4;ch++) myCalib[ch] = new calib[NumberOfDACs];

		for(int nDAC=0; nDAC<NumberOfDACs; nDAC++) for(int ch=0;ch<4;ch++){
			myCalib[ch][nDAC] = get_calib_from_xml(nDAC,ch);
			if(!suppress) printf("myCalib[%i][%i].m = %0.5f\n", ch, nDAC, myCalib[ch][nDAC].m);
			if(!suppress) printf("myCalib[%i][%i].b = %0.5f\n", ch, nDAC, myCalib[ch][nDAC].b);
		}
	}
	else{
	    // tag::code[]
	    // add node with some name
    	pugi::xml_node root = doc.append_child("root");

 	   // add description node with text child
    	pugi::xml_node descr = root.append_child("description");
 	   	descr.append_child(pugi::node_pcdata).set_value("DAC parameters");
		
		add_DAC_GPIO_Node(root, 7, 6, 5, 8, 19);
		add_DAC_Info_Node(root, 1);
					
		myGPIO = get_gpio_from_xml();
		NumberOfDACs = get_nmr_of_dacs_from_xml();
		
		for(int ch=0;ch<4;ch++){ 
			myCalib[ch] = new calib[NumberOfDACs];
			for(int nDAC=0; nDAC<NumberOfDACs; nDAC++) add_DAC_Poly_Node(root, nDAC, ch, 100, 0);
		}
		
		for(int nDAC=0; nDAC<NumberOfDACs; nDAC++) for(int ch=0;ch<4;ch++){
			myCalib[ch][nDAC] = get_calib_from_xml(nDAC,ch);
			if(!suppress) printf("myCalib[%i][%i].m = %0.5f\n", ch, nDAC, myCalib[ch][nDAC].m);
			if(!suppress) printf("myCalib[%i][%i].b = %0.5f\n", ch, nDAC, myCalib[ch][nDAC].b);
		}
		
		doc.save_file(settingsXML);
	}
	
    SYNC = myGPIO.SYNC;   //set LOW in order to write to DAC.  Data latched on rising edge
    CLK = myGPIO.CLK;     //24 falling edges per write cycle
    SDI = myGPIO.SDI;     //clocked in on falling edge of CLK
    LDAC = myGPIO.LDAC;   //DAC output updated on falling edge if SYNC is HIGH
    CLR = myGPIO.CLR;     //set LOW to clear all DACs

	printf("Initializing AD5754...\n");
	
	printf("AD5754: CLR = %i, LDAC = %i, SDI = %i, CLK = %i, SYNC = %i\n", CLR, LDAC, SDI, CLK, SYNC);
	printf("AD5754: We have %i DACs daisychained...", NumberOfDACs);
	
	if(map_peripheral(&gpio) == -1){
		printf("Failed to map the physical GPIO registers into the virtual memory space.\n");
//		return -1;
	}

	INP_GPIO(SYNC);
	OUT_GPIO(SYNC);

	INP_GPIO(CLK);
	OUT_GPIO(CLK);

	INP_GPIO(SDI);
	OUT_GPIO(SDI);

	INP_GPIO(LDAC);
	OUT_GPIO(LDAC);

	INP_GPIO(CLR);
	OUT_GPIO(CLR);

	GPIO_SET = 1 << SYNC;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLK;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << SDI;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << LDAC;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_CLR = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	
	GPIO_CLR = 1 << SDI;
	
	printf("Setting range to +/-10V and turning on all DAC chips\n");

	this->prepareToSetDAC();	
	for(int i=0; i<NumberOfDACs; i++){
		this->writeToDAC(PCR8, PCR16);
	}
	this->latchDAC();

	this->prepareToSetDAC();		
	for(int i=0; i<NumberOfDACs; i++){
		this->writeToDAC(RR8, RR16);
	}
	this->latchDAC();
	
	printf("Setting all DAC registers to 2.000 V\n");
	for(int ch=0; ch<4; ch++){
		this->prepareToSetDAC();		
		for(int i=0; i<NumberOfDACs; i++){
			this->writeToDAC(0b00000100, this->floatToDAC(0.5000) );
		}
		this->latchDAC();	
	}
}

AD5754::GPIO AD5754::getGPIO(){
    return myGPIO;
}

AD5754::AD5754(int _SYNC, int _CLK, int _SDI, int _LDAC, int _CLR, int _NumberOfDACs){
/*
Makes access to physical memory space
Need to define the DAC cable select channel
Also need to define LDAC, CLK, SDI, CLR and SYNC pins
*/
	printf("Initializing AD5754...\n");
	
	SYNC = _SYNC;	//set LOW in order to write to DAC.  Data latched on rising edge
	CLK = _CLK;		//24 falling edges per write cycle
	SDI = _SDI;		//clocked in on falling edge of CLK
	LDAC = _LDAC;	//DAC output updated on falling edge if SYNC is HIGH
	CLR = _CLR;		//set LOW to clear all DACs
	NumberOfDACs = _NumberOfDACs;
	printf("AD5754: CLR = %i, LDAC = %i, SDI = %i, CLK = %i, SYNC = %i\n", CLR, LDAC, SDI, CLK, SYNC);
	printf("AD5754: We have %i DACs daisychained...", NumberOfDACs);
	
	if(map_peripheral(&gpio) == -1){
		printf("Failed to map the physical GPIO registers into the virtual memory space.\n");
//		return -1;
	}

	INP_GPIO(SYNC);
	OUT_GPIO(SYNC);

	INP_GPIO(CLK);
	OUT_GPIO(CLK);

	INP_GPIO(SDI);
	OUT_GPIO(SDI);

	INP_GPIO(LDAC);
	OUT_GPIO(LDAC);

	INP_GPIO(CLR);
	OUT_GPIO(CLR);

	GPIO_SET = 1 << SYNC;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLK;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << SDI;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << LDAC;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_CLR = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	
	GPIO_CLR = 1 << SDI;
	
	printf("Setting range to +/-10V and turning on all DAC chips\n");
//	this->set_SYNC(LOW);

	this->prepareToSetDAC();	
	for(int i=0; i<NumberOfDACs; i++){
		this->writeToDAC(PCR8, PCR16);
	}
	this->latchDAC();
//	this->set_SYNC(HIGH);
//	for(int delay=0; delay<10; delay++);
	
//	this->set_SYNC(LOW);

	this->prepareToSetDAC();		
	for(int i=0; i<NumberOfDACs; i++){
		this->writeToDAC(RR8, RR16);
	}
	this->latchDAC();
//	this->set_SYNC(HIGH);
//	for(int delay=0; delay<10; delay++);
	
	printf("Setting all DAC registers to +2.000 V\n");
	for(int ch=0; ch<4; ch++){
		this->prepareToSetDAC();		
		for(int i=0; i<NumberOfDACs; i++){
			this->writeToDAC(0b00000100, this->floatToDAC(0.5000) );
		}
		this->latchDAC();	
	}
}

AD5754::~AD5754(void){
	printf("I'm dying, says AD5754...\n");
	unmap_peripheral(&gpio);
}

void AD5754::init(int _SYNC, int _CLK, int _SDI, int _LDAC, int _CLR, int _NumberOfDACs){
/*
Makes access to physical memory space
Need to define the DAC cable select channel
Also need to define LDAC, CLK, SDI, CLR and SYNC pins
*/
	printf("Initializing AD5754...\n");
	
	SYNC = _SYNC;	//set LOW in order to write to DAC.  Data latched on rising edge
	CLK = _CLK;		//24 falling edges per write cycle
	SDI = _SDI;		//clocked in on falling edge of CLK
	LDAC = _LDAC;	//DAC output updated on falling edge if SYNC is HIGH
	CLR = _CLR;		//set LOW to clear all DACs
	NumberOfDACs = _NumberOfDACs;
	printf("AD5754: CLR = %i, LDAC = %i, SDI = %i, CLK = %i, SYNC = %i\n", CLR, LDAC, SDI, CLK, SYNC);
	printf("AD5754: We have %i DACs daisychained...", NumberOfDACs);
	
	if(map_peripheral(&gpio) == -1){
		printf("Failed to map the physical GPIO registers into the virtual memory space.\n");
//		return -1;
	}

	INP_GPIO(SYNC);
	OUT_GPIO(SYNC);

	INP_GPIO(CLK);
	OUT_GPIO(CLK);

	INP_GPIO(SDI);
	OUT_GPIO(SDI);

	INP_GPIO(LDAC);
	OUT_GPIO(LDAC);

	INP_GPIO(CLR);
	OUT_GPIO(CLR);

	GPIO_SET = 1 << SYNC;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLK;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << SDI;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << LDAC;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_CLR = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
	
	GPIO_CLR = 1 << SDI;
	
	printf("Setting range to +/-10V and turning on all DAC chips\n");
//	this->set_SYNC(LOW);

	this->prepareToSetDAC();	
	for(int i=0; i<NumberOfDACs; i++){
		this->writeToDAC(PCR8, PCR16);
	}
	this->latchDAC();
//	this->set_SYNC(HIGH);
//	for(int delay=0; delay<10; delay++);
	
//	this->set_SYNC(LOW);

	this->prepareToSetDAC();		
	for(int i=0; i<NumberOfDACs; i++){
		this->writeToDAC(RR8, RR16);
	}
	this->latchDAC();
//	this->set_SYNC(HIGH);
//	for(int delay=0; delay<10; delay++);
	
	printf("Setting all DAC registers to +2.000 V\n");
	for(int ch=0; ch<4; ch++){
		this->prepareToSetDAC();		
		for(int i=0; i<NumberOfDACs; i++){
			this->writeToDAC(0b00000100, this->floatToDAC(0.5000) );
		}
		this->latchDAC();	
	}
}

void AD5754::setRange(uint8_t REG, uint16_t VAL){
//we can add code later to select the range properly if desired
	this->writeToDAC(REG, VAL);
}

int  AD5754::set_LDAC(int TF){
 //
 //set LDAC line
 //return HIGH or LOW, or -1 on fail
 	if(TF == HIGH){
 		GPIO_SET = 1 << LDAC;
 		for(int delay=0; delay<DELAY; delay++);
 		return HIGH;
 	}
 	if(TF == LOW){
 		GPIO_CLR = 1 << LDAC;
 		for(int delay=0; delay<DELAY; delay++);
 		return LOW;
 	}
 	
 	return -1; //should not reach here
 }

int  AD5754::set_CLR(int TF){
 //
 //set CLR line
 //return HIGH or LOW, or -1 on fail
 	if(TF == HIGH){
 		GPIO_SET = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);

 		return HIGH;
 	}
 	if(TF == LOW){
 		GPIO_CLR = 1 << CLR;
 		for(int delay=0; delay<DELAY; delay++);
 		return LOW;
 	}
 	
 	return -1; //should not reach here
 }
 
int  AD5754::set_SYNC(int TF){
 //
 //set SYNC line
 //return HIGH or LOW, or -1 on fail
 	if(TF == HIGH){
 		GPIO_SET = 1 << SYNC;
 		for(int delay=0; delay<DELAY; delay++);
 		return HIGH;
 	}
 	if(TF == LOW){
 		GPIO_CLR = 1 << SYNC;
 		for(int delay=0; delay<DELAY; delay++);
 		return LOW;
 	}
 	
 	return -1; //should not reach here
 }
 
int AD5754::writeBit(int TF){
//
// write one bit to the DAC
// cycles SCK appropriately
// 

	GPIO_SET = 1 << CLK;  //data is transferred on falling edge, so start HIGH
	for(int delay=0; delay<DELAY; delay++);
 	if(TF == HIGH){
 		GPIO_SET = 1 << SDI;
 		for(int delay=0; delay<DELAY; delay++);
 		GPIO_CLR = 1 << CLK;  //data is transferred on falling edge
 		return HIGH;
 	}
 	if(TF == LOW){
 		GPIO_CLR = 1 << SDI;
 		for(int delay=0; delay<DELAY; delay++);
 		GPIO_CLR = 1 << CLK;  //data is transferred on falling edge
 		return LOW;
 	}
 printf("Error in writeToBit: bad value\n");
 return -1; //should not reach here
}

int16_t AD5754::floatToDAC(float volt){
//convert float to 16-bit DAC value

	int16_t val = 32768*(volt/10);
	
	return val;
}

void AD5754::writeToDAC(uint8_t REG, uint16_t VAL){
//
// sends 24 bits to the SDI line of the DAC
//

		int *bits8 = get_bits(REG, 8);
		int *bits16 = get_bits(VAL, 16);

		for(int i=0; i<8; i++) this->writeBit(bits8[i]);

		for(int i=0; i<16; i++) this->writeBit(bits16[i]);
}

void AD5754::prepareToSetDAC(void){

	this->set_SYNC(HIGH);  //start with low-going transition of SYNC, need high
	 		for(int delay=0; delay<DELAY; delay++);
	this->set_LDAC(HIGH); //make sure LDAC is high before writing to DAC
	 		for(int delay=0; delay<DELAY; delay++);
	this->set_SYNC(LOW);  //start write cycle with low-going transition of SYNC
	 		for(int delay=0; delay<DELAY; delay++);

}

void AD5754::latchDAC(void){

	this->set_SYNC(HIGH); // latch data with high-going transition of SYNC
	 		for(int delay=0; delay<DELAY; delay++);
	this->set_LDAC(LOW);  // set data with low-going transition on LDAC
	 		for(int delay=0; delay<DELAY; delay++);
	
}

int AD5754::setDAC(int ch, float volt){

//	this->set_LDAC(HIGH); //make sure LDAC is high before writing to DAC
//	this->set_SYNC(LOW);  //start with SYNC low

	if(volt < -10 || volt > 10) return -1;

	uint8_t reg;
	int16_t val = 32768*(volt/10);

	switch(ch){
	case 0:    
		reg = 0b00000000;
		break;
	case 1:
		reg = 0b00000001;
		break;
	case 2:
		reg = 0b00000010;
		break;
	case 3:
		reg = 0b00000011;
		break;
	default:
		reg = 0b00000100;
		break;
	}

	this->writeToDAC(reg, val);

//	GPIO_SET = 1 << SYNC; //pull SYNC low to transfer values into DAC
//	GPIO_CLR = 1 << LDAC; //pull LDAC low to latch new DAC values and update 

return 0;
}

void AD5754::roughTest(void){

	GPIO_CLR = 1 << CLR;
	 		for(int delay=0; delay<DELAY; delay++);
	GPIO_SET = 1 << CLR;
	 		for(int delay=0; delay<DELAY; delay++);
	 		
	this->prepareToSetDAC();
	this->writeToDAC(PCR8, PCR16);
	this->latchDAC();

	this->prepareToSetDAC();
	this->writeToDAC(RR8, RR16);
	this->latchDAC();
	
	this->prepareToSetDAC();
	this->writeToDAC(0b00000100, this->floatToDAC(0.5000) );
	this->latchDAC();
	

}
