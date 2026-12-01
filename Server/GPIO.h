#include "RPI.h"
#include <sys/types.h>
#include <stdint.h>
#include "pugixml/src/pugixml.hpp"

class GPIO{
    int theGPIO[3];
    
public:
    GPIO();
    ~GPIO();
    void assignGPIO(int ch_panel, int ch_GPIO);
    void writeGPIO(int ch, int level);
    int readGPIO(int ch);
    int get_gpio_from_xml(int ch_panel);
    
private:
    pugi::xml_document doc;
    static constexpr const char* settingsXML = "/home/pi/logfiles/GPIO.xml";
    inline bool f_exists (const std::string& name);
    
    pugi::xml_node add_GPIO_Node(pugi::xml_node aNode, int ch_panel, int ch_GPIO);
};
