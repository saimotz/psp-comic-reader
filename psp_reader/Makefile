TARGET = psp_comic_reader
OBJS   = main.o format_loader.o renderer.o ui.o

PSP_LARGE_MEMORY = 1
BUILD_PRX        = 1
PSP_FW_VERSION   = 660

CFLAGS   = -O2 -G0 -Wall -Wextra -std=gnu99
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS  = $(CFLAGS)

LIBS     = -lpspgu -lpspgum -lpsppower -lz -lm

EXTRA_TARGETS   = EBOOT.PBP
PSP_EBOOT_TITLE = PSP Comic Reader
PSP_EBOOT_ICON  = ICON0.PNG
PSP_EBOOT_PIC1  = PIC1.PNG

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
