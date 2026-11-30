TARGET = jgr_jpeg
OBJS = main.o decoder.o heap.o
BUILD_PRX = 1
PSP_FW_VERSION = 660
PRX_EXPORTS = exports.exp
PSPSDK := $(shell psp-config --pspsdk-path)
CFLAGS = -Os -G0 -Wall -Wextra -std=gnu99 -ffunction-sections -fdata-sections
LDFLAGS = -Wl,--gc-sections,--undefined=__library_exports -nostartfiles
all: jgr_jpeg.prx
main.o decoder.o: ../../src/graffiti_jpeg.h
decoder.o: ../../src/graffiti_texture_size.h ../../src/graffiti_library.h
include $(PSPSDK)/lib/build.mak
