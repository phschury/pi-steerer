#include <stdio.h>
#include "GPIO.h"

//check file existence
inline bool GPIO::f_exists (const std::string& name) {
    struct stat buffer;
    return (stat (name.c_str(), &buffer) == 0);
}

GPIO::GPIO(void){
    printf("Info should be in %s\n", settingsXML);
    if(f_exists(settingsXML)){
        printf("The file %s exists! \n", settingsXML);
        pugi::xml_parse_result result = doc.load_file(settingsXML);
        
        for(int i=0; i<3; i++) theGPIO[i] = get_gpio_from_xml(i);
    }
    else{
        // tag::code[]
        // add node with some name
        pugi::xml_node root = doc.append_child("root");
        
        // add description node with text child
        pugi::xml_node descr = root.append_child("description");
        descr.append_child(pugi::node_pcdata).set_value("GPIO parameters");
        
        add_GPIO_Node(root, 0, 20);
        add_GPIO_Node(root, 1, 21);
        add_GPIO_Node(root, 2, 22);

        for(int i=0; i<3; i++) theGPIO[i] = get_gpio_from_xml(i);
        
        doc.save_file(settingsXML);
    }
    
    if(map_peripheral(&gpio) == -1){
        printf("Failed to map the physical GPIO registers into the virtual memory space.\n");
        //        return -1;
    }
    
    for(int i=0; i<3; i++){
        printf("Setting GPIO ch%i to output\n", theGPIO[i]);
        INP_GPIO(theGPIO[i]);
        OUT_GPIO(theGPIO[i]);
    }
}

GPIO::~GPIO(void){
    printf("GPIO shutting down...\n");
    unmap_peripheral(&gpio);
    doc.save_file(settingsXML);
}

pugi::xml_node GPIO::add_GPIO_Node(pugi::xml_node aNode, int ch_panel, int ch_GPIO){
    pugi::xml_node detail;
    detail = aNode.append_child("params");
    detail.append_child(pugi::node_pcdata).set_value("GPIO Detail");
    //add attributes to detail
    detail.append_attribute("ch_panel") = ch_panel;
    detail.append_attribute("ch_GPIO") = ch_GPIO;
    
    return detail;
}

int GPIO::get_gpio_from_xml(int ch_panel){
    pugi::xml_node tools = doc.child("root");
    
    int ch_GPIO = -1;
    for(pugi::xml_node tool = tools.child("params"); tool; tool = tool.next_sibling("params")){
        bool ok = (tool.attribute("ch_panel").as_int() == ch_panel);
        if(ok) ch_GPIO = tool.attribute("ch_GPIO").as_int();
    }
    return ch_GPIO;
}

void GPIO::assignGPIO(int ch_panel, int ch_GPIO){
    pugi::xml_node tools = doc.child("root");
    
    for(pugi::xml_node tool = tools.child("params"); tool; tool = tool.next_sibling("params")){
        bool ok = (tool.attribute("ch_panel").as_int() == ch_panel);
        if(ok) tool.attribute("ch_GPIO").set_value(ch_GPIO);
    }
    theGPIO[ch_panel] = ch_GPIO;
    doc.save_file(settingsXML);
}

void GPIO::writeGPIO(int ch, int level){
    printf("Now to set GPIO%i to %i\n", theGPIO[ch], level);
    if(level == 0) GPIO_CLR = 1 << theGPIO[ch];
    else GPIO_SET = 1 << theGPIO[ch];
}

int GPIO::readGPIO(int ch){
    printf("Trying to read the GPIO value for GPIO%i (%i):",ch, theGPIO[ch]);
    int level = ((GPIO_READ(theGPIO[ch]))/(1<<theGPIO[ch]) == 1);
    printf(" it is %i\n", level);
    return level;
}
