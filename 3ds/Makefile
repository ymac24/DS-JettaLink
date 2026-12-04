#---------------------------------------------------------------------------------
# 2013 VW Jetta SE 3DS Live Telemetry, Sat-Nav & Connected Media (Pro V3.15 QoL)
# Uses devkitARM, libctru, citro2d, citro3d
#---------------------------------------------------------------------------------

TARGET      := jetta_telemetry_pro_v3_15
APP_TITLE   := VW Jetta 3DS Pro V3.15
APP_AUTHOR  := Antigravity
APP_DESC    := Pro V3.15 QoL, Maps Phone Pin Push, Startup Trip Prompt, On-The-Go DTC Reset & Telemetry for Jetta 2.5L

BUILD       := build
SOURCES     := source
INCLUDES    := include $(SOURCES)

ARCH        := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS      := -g -Wall -O3 -ffunction-sections -fdata-sections -mword-relocations \
               -fomit-frame-pointer -ffast-math \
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
	@rm -rf $(BUILD) $(TARGET).3dsx $(TARGET).smdh $(TARGET).cia $(TARGET).elf

else

DEPENDS := $(OFILES:.o=.d)

all: $(OUTPUT).3dsx

$(OUTPUT).3dsx: $(OUTPUT).elf $(OUTPUT).smdh
	@echo "[3DSX] $@"
	@3dsxtool $< $@ --smdh=$(OUTPUT).smdh

$(OUTPUT).smdh:
	@echo "[SMDH] $@"
	@smdhtool --create "$(APP_TITLE)" "$(APP_DESC)" "$(APP_AUTHOR)" "" $@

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
