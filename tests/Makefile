#---------------------------------------------------------------------------------
# Host tests and compile sweep. See README.md in this directory.
#
# This builds with the *host* compiler, not devkitPPC. It produces nothing that
# runs on a Wii U — it exists so that a typo or a changed Wolfram signature is
# caught in a second rather than after a card swap and a boot (AGENTS.md §10).
#---------------------------------------------------------------------------------
CC      ?= cc
ROOT    := ..
SRC     := $(ROOT)/src
OUT     := build
SCRATCH := $(OUT)/scratch

SOEXT := $(if $(filter Darwin,$(shell uname -s)),dylib,so)
PKGCONFIG := $(shell command -v pkg-config 2>/dev/null)

ifeq ($(PKGCONFIG),)
   SDL_CFLAGS   := -I/usr/include/SDL2
   SDL_LIBS     := -lSDL2 -lSDL2_ttf
   CJSON_CFLAGS := -I/usr/include/cjson
   CJSON_LIBS   := -lcjson
   CURL_CFLAGS  :=
   CURL_LIBS    := -lcurl
else
   SDL_CFLAGS   := $(shell pkg-config --cflags sdl2 SDL2_ttf)
   SDL_LIBS     := $(shell pkg-config --libs sdl2 SDL2_ttf)
   CJSON_CFLAGS := $(shell pkg-config --cflags libcjson 2>/dev/null || echo -I/usr/include/cjson)
   CJSON_LIBS   := $(shell pkg-config --libs libcjson 2>/dev/null || echo -lcjson)
   CURL_CFLAGS  := $(shell pkg-config --cflags libcurl 2>/dev/null)
   CURL_LIBS    := $(shell pkg-config --libs libcurl 2>/dev/null || echo -lcurl)
endif

# A pkg-config that exists but cannot resolve SDL2 is worse than none: the flags come
# back empty, and the sweep then fails on `SDL_version.h' with a message that points at
# host_sdl_compat.h rather than at the missing package. common causes are SDL2 not
# installed, and a devkitPro pkg-config earlier on PATH than Homebrew's, whose SDL2_ttf
# needs a keg-only zlib.pc. Fail here, where the cause is obvious.
ifeq ($(strip $(SDL_CFLAGS)),)
   ifeq ($(wildcard /usr/include/SDL2/SDL_version.h),)
$(error SDL2 development files were not found (pkg-config gave no --cflags for sdl2/SDL2_ttf). Install the SDL2 and SDL2_ttf headers, or point PKG_CONFIG_PATH at their .pc files — on macOS put Homebrew's pkg-config first on PATH and include /opt/homebrew/opt/zlib/lib/pkgconfig)
   endif
endif

# Matches the main Makefile's convention: Wolfram is a sibling checkout and is
# optional. Present, it lets the sweep check Murmur's calls against the real SDK
# signatures instead of only the no-Wolfram configuration.
WOLFRAM_ROOT ?= $(ROOT)/../wolfram
HAVE_WOLFRAM := $(wildcard $(WOLFRAM_ROOT)/include/wolfram/session.h)

# A *host* build of Wolfram, if one exists, additionally enables the link check
# below. Build it with:
#   cmake -S ../wolfram -B ../wolfram/build-host -DWOLFRAM_BUILD_EXAMPLES=OFF
#   cmake --build ../wolfram/build-host -j8 --target wolfram
WOLFRAM_HOST_BUILD ?= $(WOLFRAM_ROOT)/build-host
# .dylib alongside .so/.a: CMake names the shared library after the host's
# convention, and a macOS checkout building Wolfram for this same link check
# gets a .dylib rather than a .so.
HAVE_WOLFRAM_LIB := $(firstword $(wildcard $(WOLFRAM_HOST_BUILD)/libwolfram.so \
                                           $(WOLFRAM_HOST_BUILD)/libwolfram.$(SOEXT) \
                                           $(WOLFRAM_HOST_BUILD)/libwolfram.a))
# Wolfram pulls cJSON in through FetchContent, so the host build carries its own
# copy rather than using a system one.
WOLFRAM_CJSON := $(firstword $(wildcard \
   $(WOLFRAM_HOST_BUILD)/_deps/cjson-build/libcjson.so \
   $(WOLFRAM_HOST_BUILD)/_deps/cjson-build/libcjson.$(SOEXT) \
   $(WOLFRAM_HOST_BUILD)/_deps/cjson-build/libcjson.a))

# The entropy seed uses wolfram/sha384.h for SHA-384, the touch input
# wolfram/drag.h and message ages wolfram/time.h, so the unit tests need a
# Wolfram checkout.
# They compile those sources directly rather than linking the whole library.
ifeq ($(HAVE_WOLFRAM),)
$(error No Wolfram checkout at $(WOLFRAM_ROOT). Clone ewanc26/wolfram there, or set WOLFRAM_ROOT)
endif
WOLFRAM_SOURCES := $(WOLFRAM_ROOT)/src/update/update_core.c \
                   $(WOLFRAM_ROOT)/src/crypto/sha384.c \
                   $(WOLFRAM_ROOT)/src/media/media_url.c \
                   $(WOLFRAM_ROOT)/src/colibri/colibri_host.c \
                   $(WOLFRAM_ROOT)/src/colibri/colibri_typed.c \
                   $(WOLFRAM_ROOT)/src/qr.c \
                   $(WOLFRAM_ROOT)/src/drag.c $(WOLFRAM_ROOT)/src/failure.c \
                   $(WOLFRAM_ROOT)/src/time.c $(WOLFRAM_ROOT)/src/util.c
# time.c's datetime check is C++, so it is built apart and the link needs the C++ runtime.
WOLFRAM_CXX_OBJ := $(OUT)/wf_syntax.o
CXXRT := $(if $(filter Darwin,$(shell uname -s)),-lc++,-lstdc++)

CFLAGS  := -std=gnu11 -g -O1 -Wall -Wextra -I$(SRC) -I$(WOLFRAM_ROOT)/include $(SDL_CFLAGS) $(CJSON_CFLAGS) $(CURL_CFLAGS) \
           -include host_sdl_compat.h
LDLIBS  := $(SDL_LIBS) $(CURL_LIBS) -lmbedcrypto -lm -lpthread

#---------------------------------------------------------------------------------
# Unit tests.
#
# Only modules that are platform-independent by construction are linked; the two
# that are not (util/paths.c, util/log.c) are replaced by host_stubs.c.
#---------------------------------------------------------------------------------
UNIT_SOURCES := \
	test_main.c \
	test_oauth.c \
	host_stubs.c \
	linkcheck_stubs.c \
	$(SRC)/cache/session_store.c \
	$(SRC)/cache/colibri_cache.c \
	$(SRC)/cache/oauth_store.c \
	$(SRC)/atproto/oauth_code.c \
	$(SRC)/atproto/oauth_flow.c \
	$(SRC)/atproto/oauth_port.c \
	$(SRC)/atproto/oauth_relay.c \
	$(SRC)/atproto/oauth_scope.c \
	$(SRC)/atproto/session_oauth.c \
	$(SRC)/atproto/colibri.c \
	$(SRC)/atproto/readqueue.c \
	$(SRC)/atproto/atproto.c \
	$(SRC)/atproto/session.c \
	$(SRC)/atproto/session_auth.c \
	$(SRC)/atproto/session_colibri.c \
	$(SRC)/app/readmark.c \
	$(SRC)/app/signin.c \
	$(SRC)/app/entropyview.c \
	$(SRC)/ui/keyboard.c \
	$(SRC)/ui/popup.c \
	$(SRC)/ui/listnav.c \
	$(SRC)/ui/imagecache.c \
	$(SRC)/ui/imageview.c \
	$(SRC)/net/http.c \
	$(SRC)/ui/render.c \
	$(SRC)/ui/theme.c \
	$(SRC)/input/input.c \
	$(SRC)/util/rng.c \
	$(SRC)/util/clock.c \
	$(SRC)/util/memreport.c \
	$(SRC)/util/userdata.c \
	$(SRC)/util/entropy.c \
	$(SRC)/util/entropy_gather.c \
	$(WOLFRAM_SOURCES)

TEST_BIN := $(OUT)/murmur-tests

#---------------------------------------------------------------------------------
# Compile sweep.
#
# Everything except the translation units that reach for devkitPro headers:
#   net/net.c     - <nn/ac.h>
#   util/log.c    - <coreinit/debug.h>, Aroma's logging module
#   util/paths.c  - <whb/sdcard.h>
#   util/heap.c   - <coreinit/memexpheap.h>
# Those are covered by the hardware pass, which is the only place they can be.
#
# main.c is swept, and matters: it owns the startup and shutdown ordering, which
# is exactly the code a hardware pass is slowest to tell you about. The Wii U
# window flags it needs are stubbed in host_sdl_compat.h. It is kept out of the
# link check below only because linkcheck_main.c supplies that binary's main().
#---------------------------------------------------------------------------------
SWEEP_SOURCES := $(filter-out \
	$(SRC)/net/net.c $(SRC)/util/log.c $(SRC)/util/paths.c \
	$(SRC)/util/heap.c, \
	$(wildcard $(SRC)/*.c $(SRC)/*/*.c))

LINK_SOURCES := $(filter-out $(SRC)/main.c, $(SWEEP_SOURCES))

.PHONY: all check sweep linkcheck pairing mockup clean

all: sweep linkcheck check pairing

#---------------------------------------------------------------------------------
sweep:
	@echo "sweep ... $(words $(SWEEP_SOURCES)) files (no Wolfram)"
	@for f in $(SWEEP_SOURCES); do \
		$(CC) -fsyntax-only $(CFLAGS) -Werror $$f || exit 1; \
	done
ifeq ($(HAVE_WOLFRAM),)
	@echo "sweep ... skipping the Wolfram configuration ($(WOLFRAM_ROOT) not found)"
else
	@echo "sweep ... same files against $(WOLFRAM_ROOT)"
	@for f in $(SWEEP_SOURCES); do \
		$(CC) -fsyntax-only $(CFLAGS) -Werror -DMURMUR_HAS_WOLFRAM=1 \
			-I$(WOLFRAM_ROOT)/include $(CJSON_CFLAGS) $$f || exit 1; \
	done
endif
	@echo "sweep ... ok"

#---------------------------------------------------------------------------------
# Link check.
#
# The sweep above is -fsyntax-only and therefore never resolves a symbol: a
# function deleted while callers remained compiles clean and fails only at link
# time. The unit-test binary catches that, but only for the without-Wolfram
# configuration — so the halves of feed.c, notifications.c and session.c behind
# MURMUR_HAS_WOLFRAM had no link coverage at all. This gives them some.
#
# Needs a host build of Wolfram and is skipped without one, so a checkout with
# only the headers still gets the sweep and the unit tests.
#---------------------------------------------------------------------------------
LINK_BIN := $(OUT)/murmur-linkcheck

linkcheck:
ifeq ($(HAVE_WOLFRAM_LIB),)
	@echo "linkcheck ... skipped (no host Wolfram build at $(WOLFRAM_HOST_BUILD))"
else
	@echo "linkcheck ... linking the Wolfram configuration"
	@mkdir -p $(OUT)
	@$(CC) $(CFLAGS) -DMURMUR_HAS_WOLFRAM=1 -I$(WOLFRAM_ROOT)/include \
		$(CJSON_CFLAGS) -o $(LINK_BIN) \
		linkcheck_main.c linkcheck_stubs.c host_stubs.c $(LINK_SOURCES) \
		$(HAVE_WOLFRAM_LIB) $(WOLFRAM_CJSON) $(LDLIBS) \
		-Wl,-rpath,$(abspath $(WOLFRAM_HOST_BUILD)) \
		-Wl,-rpath,$(abspath $(dir $(WOLFRAM_CJSON)))
	@echo "linkcheck ... ok"
endif

#---------------------------------------------------------------------------------
# How the OAuth-node client is set up (pairing_main.c). Built like the link
# check, plus MURMUR_E2E_HOST so it runs without a console's trust store or
# entropy. It replaces two Wolfram functions, so it needs a shared libwolfram.
# As with the link check, no host Wolfram build at all means a skip; a build
# that has only the static archive fails, rather than passing unchecked.
#---------------------------------------------------------------------------------
PAIRING_BIN := $(OUT)/murmur-pairing
SEND_BIN := $(OUT)/murmur-send
WOLFRAM_SHARED_LIB := $(filter-out %.a,$(HAVE_WOLFRAM_LIB))

pairing:
ifeq ($(HAVE_WOLFRAM_LIB),)
	@echo "pairing ... skipped (no host Wolfram build at $(WOLFRAM_HOST_BUILD))"
else ifeq ($(WOLFRAM_SHARED_LIB),)
	@echo "pairing ... FAILED: $(HAVE_WOLFRAM_LIB) is static; rebuild Wolfram with -DBUILD_SHARED_LIBS=ON" >&2
	@exit 1
else
	@rm -rf $(OUT)/pairing-data
	@mkdir -p $(OUT)/pairing-data
	@$(CC) $(CFLAGS) -DMURMUR_HAS_WOLFRAM=1 -DMURMUR_E2E_HOST=1 -I$(WOLFRAM_ROOT)/include \
		$(CJSON_CFLAGS) -o $(PAIRING_BIN) \
		pairing_main.c linkcheck_stubs.c host_stubs.c $(LINK_SOURCES) \
		$(WOLFRAM_SHARED_LIB) $(WOLFRAM_CJSON) $(LDLIBS) \
		-Wl,-rpath,$(abspath $(WOLFRAM_HOST_BUILD)) \
		-Wl,-rpath,$(abspath $(dir $(WOLFRAM_CJSON)))
	@./$(PAIRING_BIN) $(OUT)/pairing-data
	@rm -rf $(OUT)/send-data
	@mkdir -p $(OUT)/send-data
	@$(CC) $(CFLAGS) -DMURMUR_HAS_WOLFRAM=1 -DMURMUR_E2E_HOST=1 -I$(WOLFRAM_ROOT)/include \
		$(CJSON_CFLAGS) -o $(SEND_BIN) \
		send_main.c linkcheck_stubs.c host_stubs.c $(LINK_SOURCES) \
		$(WOLFRAM_SHARED_LIB) $(WOLFRAM_CJSON) $(LDLIBS) \
		-Wl,-rpath,$(abspath $(WOLFRAM_HOST_BUILD)) \
		-Wl,-rpath,$(abspath $(dir $(WOLFRAM_CJSON)))
	@./$(SEND_BIN) $(OUT)/send-data
endif

#---------------------------------------------------------------------------------
# UI mockups: every screen drawn by the real app and renderer from invented
# Colibri data, on the dummy video driver, saved as BMP. No network: the
# account is marked signed in and the data comes from the SD card cache. Not a
# console capture; tools/make-mockups.py turns them into docs/mockups/*.png.
# The harness supplies its own murmur_time_now(), a fixed instant, so ages and
# anything else drawn from the clock come out the same on every run.
#---------------------------------------------------------------------------------
MOCKUP_BIN := $(OUT)/murmur-mockup
MOCKUP_SOURCES := $(filter-out $(SRC)/main.c $(SRC)/util/clock.c, $(SWEEP_SOURCES)) host_stubs.c linkcheck_stubs.c \
	$(WOLFRAM_SOURCES)

mockup: $(WOLFRAM_CXX_OBJ)
	@mkdir -p $(OUT)/mockup
	@$(CC) $(CFLAGS) -DMURMUR_E2E_HOST=1 -o $(MOCKUP_BIN) mockup_main.c $(MOCKUP_SOURCES) $(WOLFRAM_CXX_OBJ) \
		$(LDLIBS) $(CXXRT) $(CJSON_LIBS)
	@./$(MOCKUP_BIN) $(OUT)/mockup ../romfs/font.ttf

check: $(TEST_BIN)
	@mkdir -p $(SCRATCH)
	@./$(TEST_BIN) $(SCRATCH)

$(WOLFRAM_CXX_OBJ): $(WOLFRAM_ROOT)/cpp/wolfram/syntax.cpp
	@mkdir -p $(OUT)
	@$(CXX) -std=c++17 -O1 -I$(WOLFRAM_ROOT)/include -c -o $@ $<

$(TEST_BIN): $(UNIT_SOURCES) $(WOLFRAM_CXX_OBJ)
	@mkdir -p $(OUT)
	@$(CC) $(CFLAGS) -o $@ $(UNIT_SOURCES) $(WOLFRAM_CXX_OBJ) $(LDLIBS) $(CXXRT) $(CJSON_LIBS)

#---------------------------------------------------------------------------------
clean:
	@rm -rf $(OUT)
