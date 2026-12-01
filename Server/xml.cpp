//#include "pugixml/src/pugixml.cpp"
#include "xml.hpp"
#include <iostream>
#include <string>
#include <stdio.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <vector>
#include <fstream>

//check file existence
inline bool f_exists (const std::string& name) {
  struct stat buffer;   
  return (stat (name.c_str(), &buffer) == 0); 
}

xml::xml(const char* path){

	theFilePath = path;

	if(f_exists(theFilePath)){
		printf("It exists! \n");
		pugi::xml_parse_result result = doc.load_file(theFilePath);
	}
	else{
	    // tag::code[]
	    // add node with some name
    	pugi::xml_node root = doc.append_child("root");

 	   // add description node with text child
    	pugi::xml_node descr = root.append_child("description");
 	   	descr.append_child(pugi::node_pcdata).set_value("DAC parameters");

		add_DAC_Node(root, 0, 0, -31.15, -1.7, 2);    
		add_DAC_Node(root, 0, 1, -30.76, -0.58, 4);    
		add_DAC_Node(root, 0, 2, -30.45, -1.67, -2);    
		add_DAC_Node(root, 0, 3, -28.7, -0.826, -4); 
		
		add_ADC_Node(root, 0, 0, 6);   
		add_ADC_Node(root, 0, 1, 2);   
		add_ADC_Node(root, 0, 2, 4);   
		add_ADC_Node(root, 0, 3, 0);
        
        add_use_ADC_Node(root, 0);
	    // end::code[]
	
//	    doc.save_file(path);
	}

}

xml::~xml(){
	std::cout << "I am dying!\n";
	std::cout << "The file was " << theFilePath << std::endl;
	doc.save_file(theFilePath);
}


pugi::xml_node xml::add_DAC_Node(pugi::xml_node aNode, int DAC, int ch, float gain, float offset, float val){

    pugi::xml_node detail;
	detail = aNode.append_child("params");
    detail.append_child(pugi::node_pcdata).set_value("DAC Detail");
    //add attributes to detail
    detail.append_attribute("DACnum") = DAC;
    detail.append_attribute("DACchannel") = ch;
    detail.append_attribute("DACgain") = gain;
    detail.append_attribute("DACoffset") = offset;
    detail.append_attribute("DACval") = val;
    
    return detail;
}

pugi::xml_node xml::add_ADC_Node(pugi::xml_node aNode, int DAC, int ch, int ADC_ch){
    pugi::xml_node detail;
	detail = aNode.append_child("ADC");
    detail.append_child(pugi::node_pcdata).set_value("ADC Detail");
    //add attributes to detail
    detail.append_attribute("DACnum") = DAC;
    detail.append_attribute("DACchannel") = ch;
    detail.append_attribute("ADC_ch") = ADC_ch;
    
    return detail;
}

pugi::xml_node xml::add_use_ADC_Node(pugi::xml_node aNode, int yn){
    pugi::xml_node detail;
    detail = aNode.append_child("Use_ADC");
    detail.append_child(pugi::node_pcdata).set_value("ADC Detail");
    //add attributes to detail
    detail.append_attribute("use") = yn;
    
    return detail;
}

int xml::get_use_ADC_from_xml(){
    int use = 0;
    for (auto node : doc.child("root").children("Use_ADC")) {
        use = node.attribute("use").as_int();
    }
    return use == 1 ? 1 : 0;
}

float xml::get_gain_from_xml(int DAC, int ch){

    pugi::xml_node tools = doc.child("root");

	float gain = -30;
	for(pugi::xml_node tool = tools.child("params"); tool; tool = tool.next_sibling("params")){
		bool ok = (tool.attribute("DACnum").as_int() == DAC);
		ok = ok && (tool.attribute("DACchannel").as_int() == ch);
		if(ok) gain = tool.attribute("DACgain").as_float();
	}
	return gain;
}

float xml::get_offset_from_xml(int DAC, int ch){

    pugi::xml_node tools = doc.child("root");

	float offset = 0;
	for(pugi::xml_node tool = tools.child("params"); tool; tool = tool.next_sibling("params")){
		bool ok = (tool.attribute("DACnum").as_int() == DAC);
		ok = ok && (tool.attribute("DACchannel").as_int() == ch);
		if(ok) offset = tool.attribute("DACoffset").as_float();
	}
	return offset;
}

float xml::get_val_from_xml(int DAC, int ch){

    pugi::xml_node tools = doc.child("root");

	float val = -30;
	for(pugi::xml_node tool = tools.child("params"); tool; tool = tool.next_sibling("params")){
		bool ok = (tool.attribute("DACnum").as_int() == DAC);
		ok = ok && (tool.attribute("DACchannel").as_int() == ch);
		if(ok) val = tool.attribute("DACval").as_float();
	}
	return val;
}

int xml::get_readback_channel_from_xml(int DAC, int ch){
    return get_use_ADC_from_xml() == 1 ? get_adc_mapping(DAC, ch) : -1;
}

int xml::get_adc_mapping(int DAC, int ch){
    int channel = -1;
    for (auto node : doc.child("root").children("ADC")) {
        if (node.attribute("DACnum").as_int(-1) == DAC && node.attribute("DACchannel").as_int(-1) == ch) {
            channel = node.attribute("ADC_ch").as_int(-1);
        }
    }
    return channel >= 0 && channel < 8 ? channel : -1;
}

void xml::set_use_ADC_from_xml(int yn){
    if (yn != 0 && yn != 1) return;
    auto root = doc.child("root");
    if (!root.child("Use_ADC")) add_use_ADC_Node(root, yn);
    for (auto node : root.children("Use_ADC")) {
        auto use = node.attribute("use");
        if (!use) use = node.append_attribute("use");
        use.set_value(yn);
    }
    doc.save_file(theFilePath);
}

void xml::set_gain_from_xml(int DAC, int ch, float gain){

    pugi::xml_node tools = doc.child("root");

	bool ok = false;
	for(pugi::xml_node tool = tools.child("params"); tool; tool = tool.next_sibling("params")){
        if(!ok){ //Once you find it, stop looking!
            ok = (tool.attribute("DACnum").as_int() == DAC);
            ok = ok && (tool.attribute("DACchannel").as_int() == ch);
            if(ok) tool.attribute("DACgain").set_value(gain);
            if(ok) printf("\n\nFound entry for ch=%i / DAC=%i\n\n", ch, DAC);
        }
    }
	if(!ok){ //add_DAC_Node(pugi::xml_node aNode, int DAC, int ch, float gain, float offset, float val)
        printf("\n\nAdding new DAC channel entry (gain)!\n\n");

		add_DAC_Node(tools, DAC, ch, gain, 0, 0);
	    doc.save_file(theFilePath);
    	doc.print(std::cout);
	}
}

void xml::set_offset_from_xml(int DAC, int ch, float offset){

    pugi::xml_node tools = doc.child("root");
	
	bool ok = false;
	for(pugi::xml_node tool = tools.child("params"); tool; tool = tool.next_sibling("params")){
        if(!ok){ //Once you find it, stop looking!
            ok = (tool.attribute("DACnum").as_int() == DAC);
            ok = ok && (tool.attribute("DACchannel").as_int() == ch);
            if(ok) tool.attribute("DACoffset").set_value(offset);
            if(ok) printf("\n\nFound entry for ch=%i / DAC=%i\n\n", ch, DAC);
        }
	}
	if(!ok){
        printf("\n\nAdding new DAC channel entry (offset)!\n\n");
		add_DAC_Node(tools, DAC, ch, 0, offset, 0);
		doc.save_file(theFilePath);
    	doc.print(std::cout);
	}

}

void xml::set_val_from_xml(int DAC, int ch, float gain){

    pugi::xml_node tools = doc.child("root");

    bool ok = false;
	for(pugi::xml_node tool = tools.child("params"); tool; tool = tool.next_sibling("params")){
        if(!ok){ //Once you find it, stop looking!
            ok = (tool.attribute("DACnum").as_int() == DAC);
            ok = ok && (tool.attribute("DACchannel").as_int() == ch);
            if(ok) tool.attribute("DACval").set_value(gain);
        }
	}
}

bool xml::set_readback_channel_from_xml(int DAC, int ch, int ADC_ch){
    pugi::xml_document updated;
    updated.reset(doc);
    pugi::xml_node root = updated.child("root");
    if (!root) return false;
    bool found = false;
    for (pugi::xml_node node = root.child("ADC"); node; node = node.next_sibling("ADC")) {
        if (node.attribute("DACnum").as_int(-1) != DAC || node.attribute("DACchannel").as_int(-1) != ch) continue;
        pugi::xml_attribute channel = node.attribute("ADC_ch");
        if (!channel) channel = node.append_attribute("ADC_ch");
        if (!channel.set_value(ADC_ch)) return false;
        found = true;
    }
    if (!found && !add_ADC_Node(root, DAC, ch, ADC_ch)) return false;

    if (!saveXmlAtomically(updated, theFilePath)) return false;
    doc.reset(updated);
    return true;
}

bool saveXmlAtomically(const pugi::xml_document& document, const char* path){
    struct stat existing;
    const bool replacing = stat(path, &existing) == 0;
    if (!replacing && errno != ENOENT) {
        perror(path);
        return false;
    }
    const std::string pattern = std::string(path) + ".XXXXXX";
    std::vector<char> temporary(pattern.begin(), pattern.end());
    temporary.push_back('\0');
    const int fd = mkstemp(temporary.data());
    if (fd < 0) {
        perror(path);
        return false;
    }
    FILE* file = fdopen(fd, "wb");
    if (!file) {
        perror(path);
        close(fd);
        unlink(temporary.data());
        return false;
    }

    pugi::xml_writer_file writer(file);
    document.save(writer);
    bool saved = fflush(file) == 0 && !ferror(file);
    if (saved && replacing) {
        struct stat created;
        saved = fstat(fd, &created) == 0 &&
            ((created.st_uid == existing.st_uid && created.st_gid == existing.st_gid) ||
             fchown(fd, existing.st_uid, existing.st_gid) == 0);
    }
    if (saved) saved = fchmod(fd, replacing ? existing.st_mode & 0777 : 0644) == 0;
    if (saved) saved = fsync(fd) == 0;
    if (!saved) perror(path);
    const bool closed = fclose(file) == 0;
    if (!closed) perror(path);
    if (saved && closed) {
        if (rename(temporary.data(), path) == 0) return true;
        perror(path);
    }
    unlink(temporary.data());
    return false;
}


void xml::print(std::ostream& stream){
	doc.print(stream);
}

void xml::write(){
	doc.print(std::cout);
	doc.save_file(theFilePath);
}
