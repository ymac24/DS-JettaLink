#---------------------------------------------------------------------------------
# 2013 VW Jetta SE 3DS Live Telemetry, Sat-Nav & Bluetooth Audio/Calls (v3.2_Bluetooth)
# Uses devkitARM, libctru, citro2d, citro3d
#---------------------------------------------------------------------------------

DEVKITPRO   ?= /opt/devkitpro
DEVKITARM   ?= $(DEVKITPRO)/devkitARM
export PATH := $(DEVKITARM)/bin:$(DEVKITPRO)/tools/bin:$(PATH)

PREFIX      := arm-none-eabi-
CC          := $(PREFIX)gcc
CXX         := $(PREFIX)g++
AS          := $(PREFIX)as
AR          := $(PREFIX)ar
OBJCOPY     := $(PREFIX)objcopy
TARGET      := jetta_telemetry_v3_2_bluetooth
APP_TITLE   := VW Jetta 3DS v3.2_Bluetooth
APP_AUTHOR  := Antigravity
APP_DESC    := v3.2_Bluetooth A2DP Audio, AVRCP Media Control, HFP Calls (Live Mic A/B/C), Telemetry & Sat-Nav for Jetta 2.5L

BUILD       := build
SOURCES     := source
INCLUDES    := include $(SOURCES)

ARCH        := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS      := -g -Wall -O3 -ffunction-sections -fdata-sections -mword-relocations \
               -fomit-frame-pointer -ffast-math -D__3DS__ \
               $(ARCH)

CXXFLAGS    := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17
ASFLAGS     := -g $(ARCH)
LDFLAGS     := -specs=3dsx.specs -g $(ARCH) -Wl,--gc-sections -Wl,-Map,$(notdir $*.map)

LIBS        := -lcitro2d -lcitro3d -lctru -lm

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)

export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
sFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
SFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.S)))

export OFILES   := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(sFILES:.s=.o) $(SFILES:.S=.o)
export INCLUDE  := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                   -I$(DEVKITPRO)/libctru/include \
                   -I$(DEVKITPRO)/portlibs/armv6k/include

export LIBPATHS := -L$(DEVKITPRO)/libctru/lib \
                   -L$(DEVKITPRO)/portlibs/armv6k/lib

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@echo "[CLEAN]"
	@rm -rf $(BUILD) $(TARGET).3dsx $(TARGET).smdh $(TARGET).cia $(TARGET).3ds $(TARGET).elf

else

DEPENDS := $(OFILES:.o=.d)

all: $(OUTPUT).3dsx

$(OUTPUT).3dsx: $(OUTPUT).elf $(OUTPUT).smdh
	@echo "[3DSX] $@"
	@3dsxtool $< $@ --smdh=$(OUTPUT).smdh

$(OUTPUT).smdh:
	@echo "[SMDH] $@"
	@smdhtool --create "$(APP_TITLE)" "$(APP_DESC)" "$(APP_AUTHOR)" "$(TOPDIR)/assets/icon.png" $@

$(OUTPUT).elf: $(OFILES)
	@echo "[LD] $@"
	@$(CC) $(LDFLAGS) $(OFILES) $(LIBPATHS) $(LIBS) -o $@

-include $(DEPENDS)

%.o: %.c
	@echo "[CC] $<"
	@$(CC) -MMD -MP -MF $(DEPSDIR)/$*.d $(CFLAGS) $(INCLUDE) -c $< -o $@

%.o: %.cpp
	@echo "[CXX] $<"
	@$(CXX) -MMD -MP -MF $(DEPSDIR)/$*.d $(CXXFLAGS) $(INCLUDE) -c $< -o $@

endif
