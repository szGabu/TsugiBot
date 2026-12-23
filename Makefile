# Makefile for TsugiBot, a Metamod-P bot plugin built on the ReGameDLL_CS
# CSBot AI.
#
# The same binary also loads as an AMX Mod X module (it exports AMXX_Query,
# AMXX_Attach and AMXX_Detach next to the Meta_* functions). AMXX wants
# module files named *_amxx: copy it to
#   addons/amxmodx/modules/tsugibot_amxx_i386.so  (Linux)
#   addons/amxmodx/modules/tsugibot_amxx.dll      (Windows)
# and add "tsugibot" to addons/amxmodx/configs/modules.ini, instead of the
# Metamod plugins.ini line. Only that way does it call monsters'
# IRelationship() through AMXX's gamedata. Loaded both ways at once, the
# first copy runs and the other stays idle.
#
# Headers come from two upstream trees:
#   METAMOD_DIR  Jussi Kivilinna's Metamod-P, the "metamod" sub-folder
#                (https://github.com/Bots-United/metamod-p)
#   HLSDK_DIR    Half-Life 25th Anniversary SDK
#                (https://github.com/ValveSoftware/halflife)
#
# Usage:
#   make linux        -> build/tsugibot_mm_i386.so  (32-bit, gcc -m32)
#   make win32        -> build/tsugibot_mm.dll      (32-bit, MinGW-w64)
#   make              -> both
#   make METAMOD_DIR=/path/to/metamod-p/metamod HLSDK_DIR=/path/to/halflife

METAMOD_DIR ?= ../metamod-p/metamod
HLSDK_DIR   ?= ../halflife

NAME    = tsugibot_mm
OUTDIR  = build

SRCS = \
	src/plugin.cpp \
	src/bot/bot_util.cpp \
	src/bot/bot.cpp \
	src/bot/bot_profile.cpp \
	src/bot/bot_weapons.cpp \
	src/bot/game_kind.cpp \
	src/bot/monster_awareness.cpp \
	src/bot/player_appearance.cpp \
	src/bot/player_teams.cpp \
	src/bot/tsugibot.cpp \
	src/bot/tsugibot_door.cpp \
	src/bot/tsugibot_init.cpp \
	src/bot/tsugibot_event.cpp \
	src/bot/tsugibot_learn.cpp \
	src/bot/tsugibot_lift.cpp \
	src/bot/tsugibot_longjump.cpp \
	src/bot/tsugibot_listen.cpp \
	src/bot/tsugibot_manager.cpp \
	src/bot/tsugibot_nav.cpp \
	src/bot/tsugibot_pathfind.cpp \
	src/bot/tsugibot_statemachine.cpp \
	src/bot/tsugibot_update.cpp \
	src/bot/tsugibot_vision.cpp \
	src/bot/tsugibot_weapon.cpp \
	src/bot/states/tsugibot_attack.cpp \
	src/bot/states/tsugibot_hide.cpp \
	src/bot/states/tsugibot_hunt.cpp \
	src/bot/states/tsugibot_idle.cpp \
	src/bot/states/tsugibot_investigate_noise.cpp \
	src/bot/states/tsugibot_move_to.cpp \
	src/bot/states/tsugibot_follow.cpp \
	src/bot/states/tsugibot_use_entity.cpp \
	src/bot/states/tsugibot_scavenge.cpp \
	src/nav/nav_area.cpp \
	src/nav/nav_file.cpp \
	src/nav/nav_node.cpp \
	src/nav/nav_path.cpp

CXX_LINUX ?= g++
CXX_WIN   ?= i686-w64-mingw32-g++

INCLUDES = -Isrc -Isrc/common \
	-I$(METAMOD_DIR) \
	-isystem $(HLSDK_DIR)/dlls \
	-isystem $(HLSDK_DIR)/engine \
	-isystem $(HLSDK_DIR)/common \
	-isystem $(HLSDK_DIR)/pm_shared \
	-isystem $(HLSDK_DIR)/public

# The ported ReGameDLL code needs C++14 (nullptr, range-for, enum bases).
# The extra -Wno-* flags only silence noise coming from the SDK headers.
# -fno-delete-null-pointer-checks: STRING() is pStringBase + offset, and an
# engine may set pStringBase to NULL and hand out absolute pointers. Clang
# (the zig toolchain) treats NULL + offset as undefined and folds the
# result to NULL, so every classname read as empty.
CXXFLAGS = -std=gnu++14 -O2 \
	-fno-exceptions -fno-rtti -fvisibility=hidden -fno-strict-aliasing \
	-fno-delete-null-pointer-checks \
	-Wall -Wno-unknown-pragmas -Wno-attributes -Wno-write-strings \
	-Wno-endif-labels -Wno-switch

GCC_ARCH = -march=i686 -mtune=generic -msse2 -mfpmath=sse
GCC_ONLY = -Wno-class-memaccess

# Linux toolchain:
#   gcc (default)  g++ -m32 with static libstdc++. The .so needs the glibc
#                  version of the build machine or newer.
#   zig            "make LINUX_TOOLCHAIN=zig" builds against glibc 2.17 with
#                  a static libc++ (pip install ziglang), so the .so loads on
#                  any Linux HLDS from the last ten years. Release builds use it.
LINUX_TOOLCHAIN ?= gcc
ZIG ?= python3 -m ziglang

ifeq ($(LINUX_TOOLCHAIN),zig)
CXX_LINUX      = $(ZIG) c++ -target x86-linux-gnu.2.17 -mcpu=pentium4
LINUX_CXXFLAGS = -fPIC $(CXXFLAGS) -Wno-date-time -Wno-unused-private-field -Wno-unused-const-variable
LINUX_LDFLAGS  = -shared -Wl,--no-undefined -s
else
LINUX_CXXFLAGS = -m32 -fPIC $(GCC_ARCH) $(CXXFLAGS) $(GCC_ONLY)
LINUX_LDFLAGS  = -m32 -shared -static-libgcc -static-libstdc++ -Wl,--no-undefined -ldl -lm -s
endif

LINUX_OBJDIR = $(OUTDIR)/obj/linux
WIN_OBJDIR   = $(OUTDIR)/obj/win32
LINUX_OBJS = $(SRCS:%.cpp=$(LINUX_OBJDIR)/%.o)
WIN_OBJS   = $(SRCS:%.cpp=$(WIN_OBJDIR)/%.o)

LINUX_TARGET = $(OUTDIR)/$(NAME)_i386.so
WIN_TARGET   = $(OUTDIR)/$(NAME).dll

.PHONY: all linux win32 clean check test

all: linux win32

linux: $(LINUX_TARGET)
win32: $(WIN_TARGET)

$(LINUX_OBJDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX_LINUX) $(LINUX_CXXFLAGS) $(INCLUDES) -MMD -MP -c $< -o $@

$(WIN_OBJDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX_WIN) $(GCC_ARCH) $(CXXFLAGS) $(GCC_ONLY) $(INCLUDES) -MMD -MP -c $< -o $@

$(LINUX_TARGET): $(LINUX_OBJS)
	$(CXX_LINUX) $(LINUX_OBJS) $(LINUX_LDFLAGS) -o $@

# --add-stdcall-alias exports GiveFnptrsToDll without the @8 decoration,
# which is the name the engine / Metamod look up.
$(WIN_TARGET): $(WIN_OBJS)
	$(CXX_WIN) -shared $(WIN_OBJS) \
		-static-libgcc -static-libstdc++ -static -Wl,--add-stdcall-alias -s -o $@

check: all
	@echo "== Linux exports"; nm -D --defined-only $(LINUX_TARGET) | grep -E 'Meta_|GiveFnptrsToDll|AMXX_'
	@echo "== Linux glibc needed"; objdump -T $(LINUX_TARGET) | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -1
	@echo "== Windows exports"; i686-w64-mingw32-objdump -p $(WIN_TARGET) | grep -E 'Meta_|GiveFnptrsToDll|AMXX_'
	@echo "== Windows DLL imports"; i686-w64-mingw32-objdump -p $(WIN_TARGET) | grep 'DLL Name'

clean:
	rm -rf $(OUTDIR)

-include $(LINUX_OBJS:.o=.d) $(WIN_OBJS:.o=.d)

# Smoke test: a fake engine + game DLL + Metamod that loads the Linux build,
# generates a nav mesh for a box-shaped test map and runs bot matches.
# "monsters" adds FL_MONSTER entities, "amxx" loads the plugin the way AMX
# Mod X does (with a fake gamedata), "dual" loads two copies at once,
# "longjump" gives everyone the long jump module and adds a deadly pit,
# "elevator" adds a mezzanine only a button-operated lift reaches, "doors"
# adds a room behind a door nothing opens (until the harness slides it open).
# "teaminfo" has teams only the TeamInfo message tells, "ffainfo" and
# "ffamodel" send a TeamInfo that groups players in a free for all, "coop"
# puts a squad of bots against monsters.
TEST_FLAGS = -m32 -std=gnu++14 -O1 -w -fpermissive -I$(METAMOD_DIR) \
	-I$(HLSDK_DIR)/dlls -I$(HLSDK_DIR)/engine -I$(HLSDK_DIR)/common \
	-I$(HLSDK_DIR)/public -I$(HLSDK_DIR)/pm_shared

$(OUTDIR)/fake_engine: tests/fake_engine.cpp
	g++ $(TEST_FLAGS) $< -o $@ -ldl

test: $(LINUX_TARGET) $(OUTDIR)/fake_engine
	cd $(OUTDIR) && mkdir -p harnessgame/addons/tsugibot && cp ../addons/tsugibot/BotProfile.db harnessgame/addons/tsugibot/ && \
		./fake_engine ./$(NAME)_i386.so full && ./fake_engine ./$(NAME)_i386.so team && \
		./fake_engine ./$(NAME)_i386.so items && ./fake_engine ./$(NAME)_i386.so gauss && \
		./fake_engine ./$(NAME)_i386.so altfire && ./fake_engine ./$(NAME)_i386.so monsters && \
		./fake_engine ./$(NAME)_i386.so amxx && ./fake_engine ./$(NAME)_i386.so dual && \
		./fake_engine ./$(NAME)_i386.so longjump && ./fake_engine ./$(NAME)_i386.so elevator && \
		./fake_engine ./$(NAME)_i386.so doors && ./fake_engine ./$(NAME)_i386.so teaminfo && \
		./fake_engine ./$(NAME)_i386.so ffainfo && ./fake_engine ./$(NAME)_i386.so ffamodel && \
		./fake_engine ./$(NAME)_i386.so coop
