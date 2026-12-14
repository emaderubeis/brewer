# Brewer — build with:  make            (then ./brewer image.fits)
#   make OPENMP=1      parallel rendering and statistics (macOS: brew install libomp)
#   make test          run the checks in tests/
#   make app           build Brewer.app (macOS); with an icon: make app ICON=logo.png
#   make install       copy the program to $(PREFIX)/bin
#   make clean

CC      ?= cc
CFLAGS  ?= -O2 -Wall -Wextra -Wno-unknown-pragmas
PREFIX  ?= /usr/local
PKGS     = gtk4 cfitsio wcslib
# libcurl through pkg-config when it knows it, else the system library
CURL    := $(shell pkg-config --exists libcurl 2>/dev/null && echo libcurl)
# stop early, naming what is missing (not for make clean)
ifeq ($(filter clean,$(MAKECMDGOALS)),)
  ifeq ($(shell command -v pkg-config),)
    $(error pkg-config is not installed (see README, Build))
  endif
  MISSING := $(shell for p in $(PKGS); do pkg-config --exists $$p || echo $$p; done)
  ifneq ($(MISSING),)
    $(error pkg-config cannot find: $(MISSING). Install their development packages, or set PKG_CONFIG_PATH (see README, Build))
  endif
  ifeq ($(CURL),)
    ifeq ($(shell printf '\043include <curl/curl.h>\n' | $(CC) -E -x c - >/dev/null 2>&1 && echo ok),)
      $(error libcurl development files are missing (curl/curl.h; see README, Build))
    endif
  endif
endif
CPPFLAGS += $(shell pkg-config --cflags $(PKGS) $(CURL))
LDLIBS   += $(shell pkg-config --libs $(PKGS) $(CURL)) $(if $(CURL),,-lcurl) -lm

ifeq ($(OPENMP),1)
  ifeq ($(shell uname),Darwin)
    OMP := $(shell brew --prefix libomp)
    CPPFLAGS += -Xpreprocessor -fopenmp -I$(OMP)/include
    LDLIBS   += -L$(OMP)/lib -lomp
  else
    CFLAGS += -fopenmp
    LDLIBS += -fopenmp
  endif
endif

SRC  = $(filter-out src/unity.c,$(wildcard src/*.c))
OBJ  = $(SRC:src/%.c=build/%.o)

brewer: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

build/%.o: src/%.c | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

build:
	mkdir -p build

test: build/test_core
	./build/test_core

build/test_core: tests/test_core.c tests/reference.h tests/reference_wcs.h tests/reference_pa.h $(wildcard src/*.c src/*.h) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -Wno-unused-function -o $@ tests/test_core.c $(LDLIBS)

app: brewer
	./make_app.sh -e ./brewer $(if $(ICON),-i $(ICON))

install: brewer
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 brewer $(DESTDIR)$(PREFIX)/bin/brewer

clean:
	rm -rf build brewer Brewer.app

.PHONY: test app install clean

-include $(OBJ:.o=.d)
