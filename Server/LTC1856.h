#include "RPI.h"
#include <sys/types.h>
#include <stdint.h>
#include <chrono>
#include "pugixml/src/pugixml.hpp"

struct calib{
    float m; // V/V
    float b; // V

    float apply(float rawVolts) const { return m * rawVolts + b; }
};

class LTC1856{
    int ch, CONVST, SCK, SDI, SDO, BUSY;
//    GPIO myGPIO;
    calib myCalib[8];
    uint8_t REG;
    uint16_t bits[16];
    static const uint8_t NAP = 2;
    static const uint8_t SLEEP = 1;
    static const uint8_t SGL = 128;
    static const uint8_t MAXRETRY = 10;
    bool suppress;
    
public:
    
    struct GPIO{
        int8_t CONVST;
        int8_t SCK;
        int8_t SDI;
        int8_t SDO;
        int8_t BUSY;
    };
    
    LTC1856(int, int, int, int, int); //_CONVST, _SCK, _SDI, _SDO, _BUSY
    explicit LTC1856(bool requireExistingSettings = false);
    ~LTC1856();
    
    bool setSuppress(bool);
    int isBusy(); // returns 1 if BUSY, 0 otherwise
    struct BusyProbe {
        bool readyBefore;
        bool sawBusyDuring;
        bool readyAfter;
    };
    BusyProbe probeBusy(); // Observe BUSY during a dedicated conversion pulse
    int startConv(std::chrono::steady_clock::time_point* sampledAt = nullptr);
    uint16_t getADC_Code(uint8_t, std::chrono::steady_clock::time_point* sampledAt = nullptr);
    float readADC(uint8_t); // returns true voltage based on calibration
    int32_t getAllADC(int16_t *); // places all ADC codes in (int16_t*) and returns sum of all codes
    float codeToFloat(int16_t); //convert ADC code to float value
    GPIO reportGPIO();
    void setGPIO(GPIO);
    bool setCalibration(uint8_t channel, calib coefficients);
    calib getCalibration(uint8_t channel) const;
    
private:
    pugi::xml_document doc;
    static constexpr const char* settingsXML = "/home/pi/logfiles/LTC1856.xml";

    GPIO myGPIO;
    
    inline bool f_exists (const std::string& name);
    pugi::xml_node add_ADC_GPIO_Node(pugi::xml_node aNode, int CONVST, int SCK, int SDI, int SDO, int BUSY);
    pugi::xml_node add_ADC_Poly_Node(pugi::xml_node aNode, int ch, float m, float b); //linear for now
    void add_default_calibration(pugi::xml_node root);
    GPIO get_gpio_from_xml();
    calib get_calib_from_xml(int ch);
};
