.PHONY: all readADC clean

all: readADC

readADC:
	$(MAKE) -C Server readADC

clean:
	$(RM) readADC
