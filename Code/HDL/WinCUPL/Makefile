PYTHON ?= python3
export CUPL_SHARED CUPL_LIB CUPL
DESIGNS := IO_DECODER MEM_DECODER
.PHONY: all clean list $(DESIGNS)

ifeq ($(strip $(DESIGN)),)
all:
	$(PYTHON) validation/build.py
else
all: $(DESIGN)
endif

list:
	@printf '%s\n' $(DESIGNS)

$(DESIGNS):
	$(PYTHON) validation/build.py --source "src/$@.pld"

clean:
	rm -rf build/IO_DECODER build/MEM_DECODER
	rm -f programming/Z80_IO_DECODE.jed programming/Z80_MEM_DECODE.jed validation/build_results.json
