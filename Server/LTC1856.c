#include <stdio.h>
#include <cmath>
#include <chrono>
#include <stdexcept>
#include "LTC1856.h"
#include "xml.hpp"

namespace {
constexpr double adcVoltsPerCount = 305.2e-6;
constexpr auto adcClockDelay = std::chrono::microseconds(1);
constexpr auto adcAcquisitionDelay = std::chrono::microseconds(4);
constexpr auto adcConversionDelay = std::chrono::microseconds(6);

void waitADC(std::chrono::microseconds duration)
{
    // A scheduler sleep is too coarse for the serial clock.
    const auto deadline = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < deadline) {
    }
}
}


//check file existence
inline bool LTC1856::f_exists (const std::string& name) {
  struct stat buffer;   
  return (stat (name.c_str(), &buffer) == 0); 
}

pugi::xml_node LTC1856::add_ADC_GPIO_Node(pugi::xml_node aNode, int CONVST, int SCK, int SDI, int SDO, int BUSY){

    pugi::xml_node detail;
	detail = aNode.append_child("GPIO_Params");
    detail.append_child(pugi::node_pcdata).set_value("GPIO Detail");
    //add attributes to detail
    detail.append_attribute("CONVST") = CONVST;
    detail.append_attribute("SCK") = SCK;
    detail.append_attribute("SDI") = SDI;
    detail.append_attribute("SDO") = SDO;
    detail.append_attribute("BUSY") = BUSY;
    
    return detail;
}

pugi::xml_node LTC1856::add_ADC_Poly_Node(pugi::xml_node aNode, int ch, float m, float b){ //linear for now

    pugi::xml_node detail;
	detail = aNode.append_child("ADC_Calibration_Params");
    detail.append_child(pugi::node_pcdata).set_value("ADC_Detail");
    //add attributes to detail
    detail.append_attribute("channel") = ch;
    detail.append_attribute("m") = m;
    detail.append_attribute("b") = b;
    
    return detail;
}

void LTC1856::add_default_calibration(pugi::xml_node root)
{
    // Express the historical factory slopes in V/V for new settings files.
    add_ADC_Poly_Node(root, 6, 0.00947703 / adcVoltsPerCount, 0.272541407);
    add_ADC_Poly_Node(root, 1, 0.000305 / adcVoltsPerCount, 0);
    add_ADC_Poly_Node(root, 2, 0.008996144 / adcVoltsPerCount, 0.234976673);
    add_ADC_Poly_Node(root, 3, 0.000305 / adcVoltsPerCount, 0);
    add_ADC_Poly_Node(root, 4, 0.009513628 / adcVoltsPerCount, 0.213213173);
    add_ADC_Poly_Node(root, 5, 0.000305 / adcVoltsPerCount, 0);
    add_ADC_Poly_Node(root, 0, 0.009448529 / adcVoltsPerCount, 0.312816173);
    add_ADC_Poly_Node(root, 7, 0.000305 / adcVoltsPerCount, 0);
}

LTC1856::GPIO LTC1856::get_gpio_from_xml(){
if(!suppress) printf("Getting GPIO info: ");
    pugi::xml_node tools = doc.child("root");

	GPIO theGPIO;
	for(pugi::xml_node tool = tools.child("GPIO_Params"); tool; tool = tool.next_sibling("GPIO_Params")){
 		theGPIO.CONVST = tool.attribute("CONVST").as_int();
 		theGPIO.SCK = tool.attribute("SCK").as_int();
 		theGPIO.SDI = tool.attribute("SDI").as_int();
 		theGPIO.SDO = tool.attribute("SDO").as_int();
  		theGPIO.BUSY = tool.attribute("BUSY").as_int();

		if(!suppress) printf("The GPIO are %i %i %i %i %i\n", theGPIO.CONVST, theGPIO.SCK, theGPIO.SDI, theGPIO.SDO, theGPIO.BUSY);
	}
	return theGPIO;
}

calib LTC1856::get_calib_from_xml(int ch){
if(!suppress) printf("\n\nGetting calibration info for ch%i\n\n", ch);
    pugi::xml_node tools = doc.child("root");

	calib thisCalib{};
	for(pugi::xml_node tool = tools.child("ADC_Calibration_Params"); tool; tool = tool.next_sibling("ADC_Calibration_Params")){
		bool ok = (tool.attribute("channel").as_int() == ch);
 		if(ok){
 			thisCalib.m = tool.attribute("m").as_float();
 			thisCalib.b = tool.attribute("b").as_float();
		}
	}
if(!suppress) printf("For ch%i V = %0.5f*Raw_ADC_V +  %0.5f\n", ch, thisCalib.m, thisCalib.b);

return thisCalib;
}

bool LTC1856::setCalibration(uint8_t channel, calib coefficients){
    if (channel >= 8 || !std::isfinite(coefficients.m) || !std::isfinite(coefficients.b)) return false;

    pugi::xml_document updated;
    updated.reset(doc);
    pugi::xml_node root = updated.child("root");
    if (!root) {
        fprintf(stderr, "Cannot save ADC calibration: %s has no loaded root element\n", settingsXML);
        return false;
    }
    bool found = false;
    for (auto node : root.children("ADC_Calibration_Params")) {
        if (node.attribute("channel").as_int(-1) != channel) continue;
        auto gain = node.attribute("m");
        auto offset = node.attribute("b");
        if (!gain) gain = node.append_attribute("m");
        if (!offset) offset = node.append_attribute("b");
        if (!gain.set_value(coefficients.m) || !offset.set_value(coefficients.b)) return false;
        found = true;
    }
    if (!found && !add_ADC_Poly_Node(root, channel, coefficients.m, coefficients.b)) return false;
    if (!saveXmlAtomically(updated, settingsXML)) return false;
    doc.reset(updated);
    myCalib[channel] = coefficients;
    return true;
}

calib LTC1856::getCalibration(uint8_t channel) const {
    return myCalib[channel];
}

void LTC1856::setGPIO(LTC1856::GPIO newGPIO){
    bool old_suppress = suppress;
    suppress = false;
    if(!suppress) printf("Setting LTC1856 GPIO info: ");
    pugi::xml_node tools = doc.child("root");
    
    for(pugi::xml_node tool = tools.child("GPIO_Params"); tool; tool = tool.next_sibling("GPIO_Params")){
        tool.attribute("CONVST").set_value(newGPIO.CONVST);
        tool.attribute("SCK").set_value(newGPIO.SCK);
        tool.attribute("SDI").set_value(newGPIO.SDI);
        tool.attribute("SDO").set_value(newGPIO.SDO);
        tool.attribute("BUSY").set_value(newGPIO.BUSY);
    }
    myGPIO.CONVST = CONVST = newGPIO.CONVST;
    myGPIO.SCK = SCK = newGPIO.SCK;
    myGPIO.SDI = SDI = newGPIO.SDI;
    myGPIO.SDO = SDO = newGPIO.SDO;
    myGPIO.BUSY = BUSY = newGPIO.BUSY;
    
    if(!suppress) printf("The GPIO are %i %i %i %i %i\n", newGPIO.CONVST, newGPIO.SCK, newGPIO.SDI, newGPIO.SDO, newGPIO.BUSY);
    
    suppress = old_suppress;
    doc.save_file(settingsXML);
    pugi::xml_parse_result result = doc.load_file(settingsXML);

}

LTC1856::LTC1856(bool requireExistingSettings){
/*
Makes access to physical memory space
Need to define the DAC cable select channel
Also need to define LOADREG, CLK and SDI pins
*/
suppress = true;
	printf("Initializing LTC1856...\n");

	printf("Info should be in %s\n", settingsXML);
	if(requireExistingSettings || f_exists(settingsXML)){
		const auto result = doc.load_file(settingsXML);
		if (!result) {
			throw std::runtime_error(std::string(settingsXML) + ": " + result.description());
		}
	}
	else{
	    // tag::code[]
	    // add node with some name
    	pugi::xml_node root = doc.append_child("root");

 	   // add description node with text child
    	pugi::xml_node descr = root.append_child("description");
 	   	descr.append_child(pugi::node_pcdata).set_value("ADC parameters");
		
		add_ADC_GPIO_Node(root, 9, 11, 14, 13, 15);
		add_default_calibration(root);
	
		doc.save_file(settingsXML);
	}

	if (requireExistingSettings) {
		const auto root = doc.child("root");
		pugi::xml_node pins;
		for (const auto node : root.children("GPIO_Params")) pins = node;
		for (const auto* name : {"CONVST", "SCK", "SDI", "SDO", "BUSY"}) {
			const int pin = pins.attribute(name).as_int(-1);
			if (pin < 0 || pin > 31) {
				throw std::runtime_error(std::string(settingsXML) + ": invalid GPIO " + name);
			}
		}
		for (int channel = 0; channel < 8; ++channel) {
			pugi::xml_node calibration;
			for (const auto node : root.children("ADC_Calibration_Params")) {
				if (node.attribute("channel").as_int(-1) == channel) calibration = node;
			}
			if (!std::isfinite(calibration.attribute("m").as_float(NAN)) ||
			    !std::isfinite(calibration.attribute("b").as_float(NAN))) {
				throw std::runtime_error(std::string(settingsXML) +
				                         ": invalid calibration for channel " + std::to_string(channel));
			}
		}
	}
	myGPIO = get_gpio_from_xml();
	for (int i = 0; i < 8; ++i) myCalib[i] = get_calib_from_xml(i);

	suppress = false;

	CONVST = myGPIO.CONVST;
	SCK = myGPIO.SCK;
	SDI = myGPIO.SDI;
	SDO = myGPIO.SDO;
	BUSY = myGPIO.BUSY;

	printf("LTC1856: CONVST = %i, SCK = %i, SDI = %i, SDO = %i, BUSY = %i\n", CONVST, SCK, SDI, SDO, BUSY);
	
	
	if(map_peripheral(&gpio) == -1){
		throw std::runtime_error("Failed to map Raspberry Pi GPIO registers");
	}

	INP_GPIO(SDI);
	OUT_GPIO(SDI);

	INP_GPIO(SCK);
	OUT_GPIO(SCK);

	INP_GPIO(CONVST);
	OUT_GPIO(CONVST);

	INP_GPIO(SDO);
	INP_GPIO(BUSY);


	GPIO_CLR = 1 << SCK;
	GPIO_SET = 1 << SDI;
	GPIO_CLR = 1 << CONVST;
	
	bits[0] = 32768;
	for(int i=1; i<16; i++) bits[i] = bits[i-1]/2;
}

LTC1856::LTC1856(int _CONVST, int _SCK, int _SDI, int _SDO, int _BUSY){
/*
Makes access to physical memory space
Need to define the DAC cable select channel
Also need to define LOADREG, CLK and SDI pins
*/
	printf("Initializing LTC1856...\n");

	if(!suppress) printf("Info should be in %s\n", settingsXML);
	if(f_exists(settingsXML)){
		printf("The file %s exists! \n", settingsXML);
		pugi::xml_parse_result result = doc.load_file(settingsXML);
	}
	else{
	    // tag::code[]
	    // add node with some name
    	pugi::xml_node root = doc.append_child("root");

 	   // add description node with text child
    	pugi::xml_node descr = root.append_child("description");
 	   	descr.append_child(pugi::node_pcdata).set_value("ADC parameters");
		
		add_ADC_GPIO_Node(root, _CONVST, _SCK, _SDI, _SDO, _BUSY);
		add_default_calibration(root);
	
		doc.save_file(settingsXML);
	}

	myGPIO = get_gpio_from_xml();
	for (int i = 0; i < 8; ++i) myCalib[i] = get_calib_from_xml(i);

	suppress = false;

	CONVST = myGPIO.CONVST;
	SCK = myGPIO.SCK;
	SDI = myGPIO.SDI;
	SDO = myGPIO.SDO;
	BUSY = myGPIO.BUSY;

	printf("LTC1856: CONVST = %i, SCK = %i, SDI = %i, SDO = %i, BUSY = %i\n", CONVST, SCK, SDI, SDO, BUSY);
	
	
	if(map_peripheral(&gpio) == -1){
		printf("Failed to map the physical GPIO registers into the virtual memory space.\n");
//		return -1;
	}

	INP_GPIO(SDI);
	OUT_GPIO(SDI);

	INP_GPIO(SCK);
	OUT_GPIO(SCK);

	INP_GPIO(CONVST);
	OUT_GPIO(CONVST);

	INP_GPIO(SDO);
	INP_GPIO(BUSY);


	GPIO_CLR = 1 << SCK;
	GPIO_SET = 1 << SDI;
	GPIO_CLR = 1 << CONVST;
	
	bits[0] = 32768;
	for(int i=1; i<16; i++) bits[i] = bits[i-1]/2;
}

LTC1856::~LTC1856(void){
	unmap_peripheral(&gpio);
}

bool LTC1856::setSuppress(bool set){
	suppress = set;
	if(suppress) printf("Suppressing troubleshooting messages from LTC1856\n");
	else printf("Enabling troubleshooting messages from LTC1856\n");
	return suppress;
}

int LTC1856::isBusy(){ 	// returns 1 if !BUSY, 0 otherwise
						// LOW indicates conversion in process, HIGH indicates ready
	int busy = (GPIO_READ(BUSY))/(1<<BUSY);
	
return !busy;
}

LTC1856::BusyProbe LTC1856::probeBusy(){
    const auto busyPinLow = [this] {
        return (*(gpio.addr + 13) & (1u << BUSY)) == 0;
    };
    if (busyPinLow()) return {false, false, false};

    waitADC(adcAcquisitionDelay);
    GPIO_SET = 1u << CONVST;
    const auto deadline = std::chrono::steady_clock::now() + adcConversionDelay;
    bool sawBusy = false;
    do {
        if (busyPinLow()) sawBusy = true;
    } while (std::chrono::steady_clock::now() < deadline);
    const bool readyAfter = !busyPinLow();
    GPIO_CLR = 1u << CONVST;
    waitADC(adcClockDelay);
    return {true, sawBusy, readyAfter};
}

int LTC1856::startConv(std::chrono::steady_clock::time_point* sampledAt){
    if (isBusy()) return -1;

    // Acquisition must finish before the rising edge starts conversion.
    waitADC(adcAcquisitionDelay);
    GPIO_SET = 1 << CONVST;
    if (sampledAt) *sampledAt = std::chrono::steady_clock::now();
    // Conversion takes up to 5 us. Keep RD high through it if tied to CONVST.
    waitADC(adcConversionDelay);
    GPIO_CLR = 1 << CONVST;
    waitADC(adcClockDelay); // Allow SDO to become valid if RD just fell.
    return isBusy() ? -1 : 0;
}

uint16_t LTC1856::getADC_Code(uint8_t ch, std::chrono::steady_clock::time_point* sampledAt){
//****************************************
// ADC code is available on the read cycle after sending REG
// 1) Send REG + 0b00000000
// 2) Start conversion
// 3) Read 16-bit ADC code
//****************************************
	GPIO_CLR = 1 << SCK;
	
	int theREG[16];
	int theCode[16];
	int theCH[3];
	int16_t code = 0;
	
	for(int i=0; i<16; i++){
		theREG[i] = 0;
		theCode[i] = 0;
	}
	for(int i=0; i<3; i++){
		theCH[i] = (ch & (1<<i)) >> i;
		theREG[i+1]=theCH[i];
	}
	theREG[0] = 1; //we want SGL mode
//	theREG[0] = 0; //we want DIFF mode
	
	//trigger the conversion
	int busy=-1;
	int retries = 0;
	do{	// if system is busy, keep trying
		busy = this->startConv(sampledAt);
		if (busy == -1) {
			++retries;
			if (!suppress) printf("ADC is busy, retry #%i...\n", retries);
			waitADC(adcConversionDelay);
		}
	}while(busy == -1 && retries < MAXRETRY); 
	if (busy == -1) throw std::runtime_error("ADC remained busy after conversion retries");
	
	for(int i=0; i<16; i++){
	//send next register and read DAC code from previous conversion
	theCode[i] = ((GPIO_READ(SDO))/(1<<SDO) == 1);
	
	if( theREG[i] == 1) GPIO_SET = 1 << SDI;
	else GPIO_CLR = 1 << SDI;

	waitADC(adcClockDelay);
	
	GPIO_SET = 1 << SCK;
	waitADC(adcClockDelay);
	GPIO_CLR = 1 << SCK;
	waitADC(adcClockDelay);
	
	code += theCode[i]*bits[i];
	}

return code;
}

float LTC1856::readADC(uint8_t ch){	// returns code for channel ch
//****************************************
// ADC code is available on the read cycle after sending REG
// 1) Send REG + 0b00000000
// 2) Start conversion
// 3) Read 16-bit ADC code
//****************************************
	GPIO_CLR = 1 << SCK;
	
	int theREG[16];
	int theCode[16];
	int theCH[3];
	int16_t code = 0;
	
	for(int i=0; i<16; i++){
		theREG[i] = 0;
		theCode[i] = 0;
	}
	for(int i=0; i<3; i++){
		theCH[i] = (ch & (1<<i)) >> i;
		theREG[i+1]=theCH[i];
	}
	theREG[0] = 1; //we want SGL mode
//	theREG[0] = 0; //we want DIFF mode
	
	//trigger the conversion
	int busy=-1;
	int retries = 0;
	do{	// if system is busy, keep trying
		busy = this->startConv();
		if(busy == -1) printf("ADC is busy, retry #%i...\n", retries++);
		if (busy == -1) waitADC(adcConversionDelay);
	}while(busy == -1 && retries < MAXRETRY); 
	
	for(int i=0; i<16; i++){
	//send next register and read DAC code from previous conversion
	theCode[i] = ((GPIO_READ(SDO))/(1<<SDO) == 1);
	
	if( theREG[i] == 1) GPIO_SET = 1 << SDI;
	else GPIO_CLR = 1 << SDI;

	waitADC(adcClockDelay);
	
	GPIO_SET = 1 << SCK;
	waitADC(adcClockDelay);
	GPIO_CLR = 1 << SCK;
	waitADC(adcClockDelay);
	
	code += theCode[i]*bits[i];
	}

return myCalib[ch].apply(codeToFloat(code));
}

int32_t LTC1856::getAllADC(int16_t *theCodes){
//****************************************
// ADC code is available on the read cycle after sending REG
// 1) Send REG + 0b00000000
// 2) Start conversion
// 3) Read 16-bit ADC code while sending next REG
//****************************************

	int sumOfAllCodes = 0;
	for(int i=0; i<8; i++) theCodes[i] = 0;

// Start by sending the registor for ch0
	for(int k=7; k>=0; k--){ // write the REGister
	   	int mask =  1 << k;
        int masked_n = REG & mask;
        int thebit = masked_n >> k;

		if( thebit == 1) GPIO_SET = 1 << SDI;
		else GPIO_CLR = 1 << SDI;

		waitADC(adcClockDelay);
		GPIO_CLR = 1 << SCK;
		waitADC(adcClockDelay);
		GPIO_SET = 1 << SCK;
    }
    for(int k=0; k<8; k++){ //send a null byte to finish the setup
		waitADC(adcClockDelay);
		GPIO_CLR = 1 << SCK;
		waitADC(adcClockDelay);
		GPIO_SET = 1 << SCK;
	}
	
	for(int ch=1; ch<=8; ch++){
	//Trigger conversion before starting the read cycle
		int busy=-1;
		int retries = 0;
		do{	// if system is busy, keep trying
			busy = this->startConv();
			if(busy == -1) printf("ADC is busy, retry #%i...\n", retries++);
		}while(busy == -1);

	//Don't proceed until conversion is complete
		busy = this->isBusy();
		do{
			busy = this->isBusy();
		}while(busy == 1);

	//Convert REG to 16-bit for each of programming		
		int16_t REG16 = 256*(SGL + 16*ch); //don't use differential channels
	
		GPIO_SET = 1 << SCK;
	
		for(int k=15; k>=0; k--){ // write the REGister

	//Send REG16 bit
	    	int mask =  1 << k;
    	    int masked_n = REG & mask;
        	int thebit = masked_n >> k;

			if( thebit == 1) GPIO_SET = 1 << SDI;
			else GPIO_CLR = 1 << SDI;

	//Read ADC code bit
			if( (GPIO_READ(SDO))/(1<<SDO) == 1) theCodes[ch-1] +=(1<<k);

	//Next clock cycle
			waitADC(adcClockDelay);
			GPIO_CLR = 1 << SCK;
			waitADC(adcClockDelay);
			GPIO_SET = 1 << SCK;
    	}
    	
	sumOfAllCodes += theCodes[ch-1];
	}

return sumOfAllCodes;
}

float LTC1856::codeToFloat(int16_t theCode){

return theCode * adcVoltsPerCount;
}

LTC1856::GPIO LTC1856::reportGPIO(){
    return myGPIO;
}
