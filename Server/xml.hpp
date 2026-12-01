#pragma once

#include "pugixml/src/pugixml.hpp"
#include <iostream>
#include <string>
#include <stdio.h>
#include <time.h>
#include <sys/stat.h>
#include <fstream>

bool saveXmlAtomically(const pugi::xml_document& document, const char* path);

//    inline bool f_exists (const std::string& name);
    
class xml{
    pugi::xml_document doc;
    
public:
    const char* theFilePath;

    xml(const char* path);
    ~xml();
//    pugi::xml_node add_ADC_Node(pugi::xml_node aNode, int CONVST, int SCK, int SDI, int SDO, int BUSY);
    pugi::xml_node add_DAC_Node(pugi::xml_node aNode, int DAC, int ch, float gain, float offset, float val);
    pugi::xml_node add_ADC_Node(pugi::xml_node aNode, int DAC, int ch, int ADC_ch);
    pugi::xml_node add_use_ADC_Node(pugi::xml_node aNode, int yn);
    float get_gain_from_xml(int DAC, int ch);
    float get_offset_from_xml(int DAC, int ch);
    float get_val_from_xml(int DAC, int ch);
    int get_readback_channel_from_xml(int DAC, int ch);
    int get_adc_mapping(int DAC, int ch);
    int get_use_ADC_from_xml();
    
    void set_gain_from_xml(int DAC, int ch, float gain);
    void set_offset_from_xml(int DAC, int ch, float offset);
    void set_val_from_xml(int DAC, int ch, float gain);
    bool set_readback_channel_from_xml(int DAC, int ch, int ADC_ch);
    void set_use_ADC_from_xml(int yn);

    void print(std::ostream &stream);
	void write();
};
