.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR 		?= 	$(CURDIR)
include $(DEVKITARM)/3ds_rules

CTRPFLIB	?=	$(DEVKITPRO)/libctrpf

TARGET		:= 	3ds-Randomizer
PLGINFO 	:= 	3ds-Randomizer.plgInfo

BUILD		:= 	Build
INCLUDES	:= 	Includes Sources/core Sources/ui
SOURCES 	:= 	Sources Sources/core Sources/ui Sources/jpkb

VERSION		?= 	$(shell git describe --tags --always 2>/dev/null)
COMMIT		:= 	$(shell git rev-parse --short HEAD 2>/dev/null)

ifeq ($(strip $(COMMIT)),)
	COMMIT	:=  0
endif
ifeq ($(strip $(VERSION)),)
	VERSION	:=  dev
endif

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH		:=	-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS		:=	$(ARCH) -Os -mword-relocations \
				-fomit-frame-pointer -ffunction-sections -fno-strict-aliasing \
				-Wall -Wextra -Wno-unused -DCOMMIT_HASH="0x$(COMMIT)" -DPLUGIN_VERSION=\"$(VERSION)\"

CFLAGS		+=	$(INCLUDE) -D__3DS__

CXXFLAGS	:= $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++20 -Wno-psabi

ASFLAGS		:=	$(ARCH)
LDFLAGS		:= -T $(TOPDIR)/3gx.ld $(ARCH) -Os -Wl,--gc-sections,--strip-discarded,--strip-debug,-Map,$(OUTPUT).map \
			-Wl,--wrap=_ZN18CTRPluginFramework4Icon10DrawFolderEii \
			-Wl,--wrap=_ZN18CTRPluginFramework4Icon10DrawFolderERNS_6VectorIiEE \
			-Wl,--wrap=_ZNK18CTRPluginFramework6Window4DrawEv

LIBS		:= -lctrpf -lctru -lm
LIBDIRS		:= 	$(CTRPFLIB) $(CTRULIB) $(TOPDIR) $(PORTLIBS)

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)
export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
					$(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES			:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES			:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))

export LD 		:= 	$(CXX)
export OFILES	:=	$(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I $(CURDIR)/$(dir) ) \
					$(foreach dir,$(LIBDIRS),-I $(dir)/include) \
					$(foreach dir,$(LIBDIRS),-I $(dir)/include/freetype2) \
					-I $(CURDIR)/$(BUILD) \
					-I $(CURDIR)/ctrpf/include

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L $(dir)/lib)

.PHONY: $(BUILD) clean all re send

#---------------------------------------------------------------------------------
all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

#---------------------------------------------------------------------------------
clean:
	@echo clean ... 
	@rm -fr $(BUILD) $(OUTPUT).3gx $(OUTPUT).elf

re: clean all

#---------------------------------------------------------------------------------

else

DEPENDS	:=	$(OFILES:.o=.d)

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
$(OUTPUT).3gx : $(OFILES)

#---------------------------------------------------------------------------------
# you need a rule like this for each extension you use as binary data
#---------------------------------------------------------------------------------
%.bin.o	:	%.bin
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@$(bin2o)

#---------------------------------------------------------------------------------
# .PRECIOUS: %.elf
%.3gx: %.elf
#---------------------------------------------------------------------------------
	@echo creating $(notdir $@)
	@if $(PREFIX)nm $(word 1, $^) | grep -q __wrap__ZN18CTRPluginFramework4Icon10DrawFolder; then echo "folder icon: replaced"; else echo "folder icon: NOT replaced (DrawFolder not called from outside)"; fi
	@if $(PREFIX)nm $(word 1, $^) | grep -q __wrap__ZNK18CTRPluginFramework6Window4DrawEv; then echo "menu band: added"; else echo "menu band: NOT added"; fi
	@if grep -q 'libctrpf.a(KeyboardImpl' $(OUTPUT).map; then echo "japanese keyboard: NOT used (library KeyboardImpl linked)"; elif $(PREFIX)nm $(word 1, $^) | grep -q _RunJapanese; then echo "japanese keyboard: used"; else echo "japanese keyboard: NOT used"; fi
	@echo "size: 3gx 本体（.o ごと、大きい順）"; $(PREFIX)size $(OFILES) | sort -k4 -n -r | head -25
	@echo "size: 大きい関数・表（上位 30）"; $(PREFIX)nm -C --size-sort -S $(word 1, $^) | tail -30
	@$(PREFIX)size $(word 1, $^)
	@3gxtool -s -d $(word 1, $^) $(TOPDIR)/$(PLGINFO) $@

-include $(DEPENDS)

#---------------------------------------------------------------------------------
endif
