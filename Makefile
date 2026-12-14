CXX ?= clang++
PYTHON ?= python3
CXXFLAGS ?= -std=c++20 -O2 -g -Wall -Wno-unused-function
CXXFLAGS += -Isrc -Isrc/z80 -Ibuild/gen -pthread -ffp-contract=off $(EXTRA_CFLAGS)
SDL_CFLAGS ?= $(shell pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
SDL_LIBS ?= $(shell pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
EGL_LIBS ?= -lEGL
OBJ = build/obj
BIN = build/bin
GEN = build/gen
DISASM = build/disasm
AKMW = third_party/akmw

ifeq ($(ROM),)
ROM := $(shell for f in roms/*.sms roms/*.SMS; do if [ -f "$$f" ]; then printf '%s' "$$f"; break; fi; done)
endif
ifeq ($(ROM),disasm)
override ROM := $(DISASM)/rev1.sms
endif
ifneq ($(word 2,$(ROM)),)
ROM_COPY := $(shell mkdir -p $(GEN) && { cmp -s "$(ROM)" $(GEN)/input.sms || cp "$(ROM)" $(GEN)/input.sms; } && echo $(GEN)/input.sms)
ifeq ($(ROM_COPY),)
$(error couldn't read the ROM "$(ROM)")
endif
override ROM := $(ROM_COPY)
endif

ENGINE = src/engine/engine.cpp src/engine/verify.cpp src/engine/hooks.cpp $(GEN)/ak_routines.cpp
CORE = src/sms/sms.cpp src/sms/vdp.cpp src/sms/psg.cpp src/rt/rec.cpp src/host/game.cpp src/host/miracle.cpp src/host/arena.cpp src/host/food.cpp src/host/title_art.cpp src/host/icons.cpp src/host/i18n.cpp src/host/text.cpp src/host/msgtext.cpp src/host/endtext.cpp src/host/menu_sfx.cpp src/host/fm.cpp src/host/zip.cpp third_party/emu2413/emu2413.c third_party/puff/puff.c $(ENGINE) \
       src/render/build.cpp src/render/akwide.cpp src/render/artpack.cpp src/render/cells.cpp src/render/glyphs.cpp $(GEN)/z80_interp.cpp \
       $(GEN)/ak_rec.cpp
RENDER = src/render/renderer.cpp src/render/gl.cpp src/render/gfx_gl.cpp $(GEN)/shaders.cpp
APP = src/host/main.cpp src/host/menu.cpp src/host/settings.cpp src/render/gfx_sdlgpu.cpp
PACKGEN = src/pack/packgen.cpp src/pack/dumps.cpp src/pack/enhance.cpp src/pack/backdrops.cpp src/pack/writepng.cpp
objs = $(patsubst %.c,$(OBJ)/%.o,$(patsubst %.cpp,$(OBJ)/%.o,$(1)))

all: $(BIN)/alexkidd $(BIN)/akrun

check-rom:
	@if [ -z "$(ROM)" ]; then echo "No ROM: make ROM=path/to/your/alex-kidd.sms (USA/Europe or Rev 1), or put it in roms/."; \
	  echo "(ROM=disasm builds the game from the disassembly in $(AKMW) instead.)"; exit 1; fi

$(DISASM)/rev%.json: $(shell find $(AKMW)/src -type f 2>/dev/null) tools/akasm/akasm.py tools/akasm/z80.py tools/akasm/expr.py
	@mkdir -p $(DISASM)
	$(PYTHON) -I tools/akasm/akasm.py --src $(AKMW)/src --rev $* --out $(DISASM)/rev$*.sms --map $@
$(DISASM)/rev1.sms: $(DISASM)/rev1.json
$(DISASM)/rev0.sms: $(DISASM)/rev0.json

$(GEN)/rom.txt: FORCE | check-rom
	@mkdir -p $(GEN)
	@echo "$(abspath $(ROM))" > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv $@.tmp $@
FORCE:
$(GEN)/ak_syms.h: $(GEN)/ak_rec.cpp
$(GEN)/ak_cost.h: $(GEN)/ak_rec.cpp
$(GEN)/ak_routines.cpp: $(GEN)/ak_rec.cpp
$(GEN)/ak_rec.cpp: $(DISASM)/rev0.json $(DISASM)/rev1.json tools/akgen/akgen.py tools/akgen/z80tab.py tools/akgen/routines.py \
                  tools/akgen/routines.txt tools/akgen/patches.py $(wildcard tools/akgen/patches/*.patch) $(GEN)/rom.txt $(ROM)
	@mkdir -p $(GEN)
	$(PYTHON) -I tools/akgen/akgen.py --rom "$(ROM)" --disasm $(DISASM) --src $(AKMW) --out $(GEN)/ak_rec.cpp \
	  --syms $(GEN)/ak_syms.h --costs $(GEN)/ak_cost.h --routines $(GEN)/ak_routines.cpp \
	  --routine-list tools/akgen/routines.txt --patches tools/akgen/patches --extra tools/akgen/extra_entries.txt
$(GEN)/z80_interp.cpp: tools/akgen/gen_interp.py tools/akgen/z80tab.py
	@mkdir -p $(GEN)
	$(PYTHON) -I tools/akgen/gen_interp.py $@
$(GEN)/shaders.cpp: $(wildcard shaders/*.glsl) tools/embed_shaders.py
	@mkdir -p $(GEN)
	$(PYTHON) -I tools/embed_shaders.py shaders $@

$(OBJ)/%.o: %.cpp | $(GEN)/ak_syms.h $(GEN)/ak_cost.h
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@
$(OBJ)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(filter-out -std=% -Wall -Wno-unused-function,$(CXXFLAGS)) -std=gnu99 -w -MMD -MP -c $< -o $@
REC_OPT ?= -O1
$(OBJ)/$(GEN)/ak_rec.o: $(GEN)/ak_rec.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(REC_OPT) -c $< -o $@
$(OBJ)/$(GEN)/ak_routines.o: $(GEN)/ak_routines.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(REC_OPT) -c $< -o $@
$(call objs,$(APP)): CXXFLAGS += $(SDL_CFLAGS)

ifneq ($(findstring apple,$(shell $(CXX) -dumpmachine 2>/dev/null)),)
$(BIN)/alexkidd: LDFLAGS += -lobjc
endif
ifneq ($(findstring mingw,$(shell $(CXX) -dumpmachine 2>/dev/null)),)
$(BIN)/alexkidd: LDFLAGS += -lwinmm
endif
APP_ID := $(or $(AK_VERSION),$(shell git describe --tags --always 2>/dev/null || echo local)$(shell git diff --quiet HEAD 2>/dev/null || echo +))
$(OBJ)/src/host/main.o: FORCE
$(OBJ)/src/host/main.o: override CXXFLAGS += -DAK_BUILD_ID='"$(APP_ID)"'
$(BIN)/alexkidd: $(call objs,$(CORE) $(RENDER) $(APP) $(PACKGEN))
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(SDL_LIBS) $(LDFLAGS)

ifeq ($(AKRUN_EGL),1)
AKRUN_FLAGS = -DAK_EGL
AKRUN_EXTRA = $(call objs,$(RENDER) src/host/menu.cpp)
AKRUN_LIBS = $(EGL_LIBS)
ifeq ($(AKRUN_SDLGPU),1)
AKRUN_FLAGS += -DAK_SDLGPU $(SDL_CFLAGS)
AKRUN_EXTRA += $(call objs,src/render/gfx_sdlgpu.cpp)
AKRUN_LIBS += $(SDL_LIBS)
$(call objs,src/render/gfx_sdlgpu.cpp): CXXFLAGS += $(SDL_CFLAGS)
else
AKRUN_EXTRA += $(call objs,src/render/gfx_nogpu.cpp)
endif
endif
$(OBJ)/src/tools/akrun.o: CXXFLAGS += $(AKRUN_FLAGS)
$(BIN)/akrun: $(call objs,$(CORE) src/tools/akrun.cpp src/host/settings.cpp) $(AKRUN_EXTRA)
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(AKRUN_LIBS) $(LDFLAGS)

akrun: $(BIN)/akrun

$(BIN)/akplay: $(call objs,$(CORE) src/tools/akplay.cpp src/render/gfx_nogpu.cpp)
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

akplay: $(BIN)/akplay

$(BIN)/aktas: $(call objs,$(CORE) src/tools/aktas.cpp src/render/gfx_nogpu.cpp)
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

aktas: $(BIN)/aktas

$(BIN)/akpack: $(call objs,$(CORE) $(PACKGEN) src/tools/akpack.cpp)
	@mkdir -p $(BIN)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

akpack: $(BIN)/akpack

clean:
	rm -rf build/obj build/bin build/gen

.PHONY: all clean check-rom akrun akpack FORCE
-include $(shell find $(OBJ) -name '*.d' 2>/dev/null)
