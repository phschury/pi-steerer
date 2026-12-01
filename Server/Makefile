TARGET := servSteerer2026
SOURCES := Server2.c GPIO.c RPI.c xml.cpp

# Server2.c includes the DAC, ADC, and pugixml implementations.
INCLUDED_SOURCES := AD5754.c LTC1856.c pugixml/src/pugixml.cpp
HEADERS := Server2.h AD5754.h LTC1856.h GPIO.h RPI.h xml.hpp \
           pugixml/src/pugixml.hpp pugixml/src/pugiconfig.hpp
SLACK_LIBS := -lcurl

.PHONY: all clean readADC

all: $(TARGET)

$(TARGET): $(SOURCES) $(INCLUDED_SOURCES) $(HEADERS) Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=gnu++14 -pthread -x c++ $(filter %.c,$(SOURCES)) -x none $(filter %.cpp,$(SOURCES)) $(LDFLAGS) $(LDLIBS) $(SLACK_LIBS) -o $@

readADC: ../readADC

../readADC: ../readADC.cpp ../readADC.hpp LTC1856.c LTC1856.h RPI.c RPI.h \
            xml.cpp xml.hpp pugixml/src/pugixml.cpp pugixml/src/pugixml.hpp \
            pugixml/src/pugiconfig.hpp Makefile
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=gnu++14 -pthread -x c++ $(filter %.c,$^) -x none $(filter %.cpp,$^) $(LDFLAGS) $(LDLIBS) -o $@

clean:
	$(RM) $(TARGET) ../readADC
