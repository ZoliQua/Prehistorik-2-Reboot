
SDL_CFLAGS := `sdl2-config --cflags`
SDL_LIBS   := `sdl2-config --libs`

MODPLUG_LIBS ?= -lmodplug

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
# Homebrew headers and libraries (SDL2, libmodplug)
CPPFLAGS += -I/opt/homebrew/include
LDFLAGS += -L/opt/homebrew/lib
CFLAGS ?= -O2
endif

# macOS has no objcopy: the hidden symbols stay local to each game_*.o anyway
OBJCOPY := $(shell command -v objcopy 2>/dev/null)
LOCALIZE = $(if $(OBJCOPY),$(OBJCOPY) --localize-hidden $@,@true)

BB := decode.c game.c level.c objects.c resource.c screen.c sound.c staticres.c tiles.c unpack.c
JA := game.c level.c resource.c screen.c sound.c staticres.c unpack.c
P2 := bosses.c game.c level.c menu_ext.c monsters.c resource.c screen.c sound.c staticres.c unpack.c

BB_SRCS := $(foreach f,$(BB),bb/$f)
JA_SRCS := $(foreach f,$(JA),ja/$f)
P2_SRCS := $(foreach f,$(P2),p2/$f)
TOP_SRCS := main.c mixer.c sys_sdl2.c util.c xbr.c hd.c
SRCS := $(BB_SRCS) $(JA_SRCS) $(P2_SRCS) $(TOP_SRCS)
OBJS := $(SRCS:.c=.o)
DEPS := $(SRCS:.c=.d)

CPPFLAGS += -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wpedantic -MMD $(SDL_CFLAGS) -I. -g

all: blues

game_bb.o: CPPFLAGS += -fvisibility=hidden

game_bb.o: $(BB_SRCS:.c=.o)
	ld -r -o $@ $^
	$(LOCALIZE)

game_ja.o: CPPFLAGS += -fvisibility=hidden

game_ja.o: $(JA_SRCS:.c=.o)
	ld -r -o $@ $^
	$(LOCALIZE)

game_p2.o: CPPFLAGS += -fvisibility=hidden

game_p2.o: $(P2_SRCS:.c=.o)
	ld -r -o $@ $^
	$(LOCALIZE)

blues: main.o mixer.o sys_sdl2.o util.o xbr.o hd.o game_bb.o game_ja.o game_p2.o
	$(CC) $(LDFLAGS) -o $@ $^ $(SDL_LIBS) $(MODPLUG_LIBS)

# the macOS application bundle (APP=path/to/Prehistorik 2.app)
APP ?= ../Prehistorik 2.app
pre2-editor: mac/editor/main.m mac/editor/server.c mac/editor/server.h
	$(CC) -O2 -fobjc-arc -Wall -o $@ mac/editor/main.m mac/editor/server.c -framework Cocoa -framework WebKit

editor-page:
	./web/build_editor.sh

app: blues pre2-editor editor-page
	./mac/bundle.sh "$(APP)"

web:
	./web/build.sh

clean:
	rm -f $(OBJS) $(DEPS) *.o *.d pre2-editor

.PHONY: app web editor-page clean

-include $(DEPS)
