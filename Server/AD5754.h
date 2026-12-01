#include "RPI.h"
#include <sys/types.h>
#include <stdint.h>
#include "pugixml/src/pugixml.cpp"

#define HIGH 1
#define LOW 0

#define p5V 0
#define p10V 1
#define p10d8V 2
#define pm5V 3
#define pm10V 4
#define pm10d8V 5

#define powerDAC0 1
#define powerDAC1 2
#define powerDAC2 4
#define powerDAC3 8
#define powerAllDAC 15

#define DAC0 000
#define DAC1 001
#define DAC2 010
#define DAC3 011

#define powerUpCntl 6
#define range 8
#define pwr 16
#define cntl 25

//              0123456789ABCDEF
#define PCR8  0b00010000            //Power Control Register
#define PCR16 0b0000000000001111    //Power Control value to turn on DAC
#define RR8   0b00001100            //Range Control Register
#define RR16  0b0000000000000100    //Range Control value to set +/-10V range
//#define RR16  0b0000000000000000    //Range Control value to set 0~5V range


int *get_bits(int n, int bitswanted); //get array of 1's and 0's

class AD5754{
    
    int SYNC, CLK, SDI, LDAC, CLR, NumberOfDACs;
    bool suppress;
    //        float y0[16], y1[16], y2[16];        //each OpAmp has response Vset = y0+y1*V+y2*V
    
public:
    
    struct calib{
        float m;
        float b;
    };
    
    struct GPIO{
        int8_t SYNC;
        int8_t CLK;
        int8_t SDI;
        int8_t LDAC;
        int8_t CLR;
    };
    
    AD5754(void);
    AD5754(int, int, int, int, int, int); //SYNC, CLK, SDI, LDAC, CLR, NumberOfDACs
    ~AD5754();
    void init(int, int, int, int, int, int); //SYNC, CLK, SDI, LDAC, CLR, NumberOfDACs);
    
    void setRange(uint8_t, uint16_t);
    int  set_LDAC(int);                         //set LDAC line
    int  set_CLR(int);                            //set CLR line
    int  set_SYNC(int);                            //set SYNC line
    int  writeBit(int);                            //write one bit to DAC
    
    void writeToDAC(uint8_t REG, uint16_t VAL); //send register and value to DAC
    int16_t floatToDAC(float);                        //convert float to DAC value
    
    void prepareToSetDAC(void); //set LDAC and SYNC before setDAC
    int setDAC(int, float);                        //set DAC1 output channel
    void latchDAC(void);
    
    void roughTest(void);
    GPIO getGPIO();
    void setGPIO(AD5754::GPIO);
    int get_nmr_of_dacs_from_xml();
	void set_nmr_of_dacs_from_xml(int);
    
private:
    pugi::xml_document doc;
    pugi::xml_parse_result result;
    static constexpr char* settingsXML = (char *)"/home/pi/logfiles/AD5754.xml";
    GPIO myGPIO;
    const int DELAY = 1000;
    calib *myCalib[4];
    
    inline bool f_exists (const std::string& name);
    pugi::xml_node add_DAC_GPIO_Node(pugi::xml_node aNode, int SYNC, int CLK, int SDI, int LDAC, int CLR);
    pugi::xml_node add_DAC_Info_Node(pugi::xml_node aNode, int NmrDACs);
    pugi::xml_node add_DAC_Poly_Node(pugi::xml_node aNode, int nDAC, int ch, float m, float b); //linear for now
    GPIO get_gpio_from_xml();
    calib get_calib_from_xml(int nDAC, int ch);
//    int get_nmr_of_dacs_from_xml();
    
};
