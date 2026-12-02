# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 D-Modem Authors
#
# Springboard to CMake. CMake builds this project. This Makefile only calls
# CMake, so that the usual make commands operate:
#
#   make                       configure (if necessary) and build all
#   make <target>...           build only these CMake targets
#   make install               build all, then install all
#   make install <name>...     build all, then install only these install
#                              components
#   make test                  build all, then run the tests (ctest)
#   make components            show the install components
#   make targets               show the CMake targets
#   make configure             run the CMake configure step again
#   make clean                 remove what the build made (keep the cache)
#   make distclean             remove the build directory
#
# Settings (on the command line or in the environment):
#
#   BUILD_DIR=build            the CMake build directory
#   BUILD_TYPE=Release         CMAKE_BUILD_TYPE (default: the default of
#                              the project)
#   GENERATOR=Ninja            the CMake generator (default: Ninja if it is
#                              installed, else Unix Makefiles). It applies
#                              only to a new build directory.
#   PREFIX=/usr/local          the install prefix
#   DESTDIR=...                the staging root, for packaging
#   CMAKE_ARGS="-DX=Y ..."     more arguments for the configure step
#   JOBS=N                     the number of parallel build jobs
#   CTEST_ARGS="-L quick"      more arguments for ctest (make test)
#   TOOLCHAIN=file.cmake       CMAKE_TOOLCHAIN_FILE, for a cross build
#
# When a setting that the configure step uses changes, the next make
# configures again.

# Settings of this project:
#
#   CLANG_RETRO=/opt/clang-retro  the clang-retro toolchain package, for the
#                              driver and the engine (CLANG_DOS, its old name,
#                              also operates)
#   DMODEM=../D-Modem          a D-Modem checkout, for the engine and the INFs
#
# The targets of this project:
#
#   make test                  the tests of the shared code, on this machine
#   make driver                dmodem.sys and dmodem.pdb, with clang-retro
#   make check                 the imports of dmodem.sys: 2000, 98 SE, ME
#   make inf                   inf/*.inf from the INF of D-Modem
#   make inf-check             make sure that inf/*.inf agree with D-Modem
#   make engine                dmodem-svc.exe and its imports: 98, 2000
#   make engine-test           the loopback line of the engine, on this machine
CLANG_RETRO ?= $(or $(CLANG_DOS),/opt/clang-retro)
DMODEM ?= ../D-Modem
PROJECT_CMAKE_ARGS = -DCLANG_RETRO=$(abspath $(CLANG_RETRO)) -DDMODEM=$(abspath $(DMODEM))

CMAKE ?= cmake
CTEST ?= ctest
BUILD_DIR ?= build
BUILD_TYPE ?=
GENERATOR ?= $(if $(shell command -v ninja 2>/dev/null),Ninja,Unix Makefiles)
PREFIX ?= /usr/local
JOBS ?=
TOOLCHAIN ?=
CMAKE_ARGS ?=
CTEST_ARGS ?=

# The configure arguments. A change to them starts a new configure step.
CONFIGURE_ARGS = $(if $(BUILD_TYPE),-DCMAKE_BUILD_TYPE=$(BUILD_TYPE)) \
	-DCMAKE_INSTALL_PREFIX=$(PREFIX) \
	$(if $(TOOLCHAIN),-DCMAKE_TOOLCHAIN_FILE=$(abspath $(TOOLCHAIN))) \
	$(PROJECT_CMAKE_ARGS) $(CMAKE_ARGS)

PARALLEL = --parallel $(JOBS)
STAMP = $(BUILD_DIR)/.springboard-args

# The goals that this Makefile operates itself. All other goals are CMake
# targets, or install components after "install".
OWN_GOALS = all install test components targets configure clean distclean \
	reconfigure-if-needed
NAMES = $(filter-out $(OWN_GOALS),$(MAKECMDGOALS))
INSTALL_GOAL = $(filter install,$(MAKECMDGOALS))

# Make must not use its built-in rules, must not run goals in parallel, and
# must not look for files with the same names as the goals (for example, a
# directory with the same name as a CMake target).
MAKEFLAGS += --no-builtin-rules
.SUFFIXES:
.NOTPARALLEL:
.PHONY: $(OWN_GOALS) $(NAMES)

# Build all targets, or only the targets on the command line.
all: reconfigure-if-needed
	$(CMAKE) --build $(BUILD_DIR) $(PARALLEL)

# Configure the build directory when it has no cache, or when the configure
# arguments changed since the last configure step.
reconfigure-if-needed:
	@args='$(strip $(CONFIGURE_ARGS))'; \
	if [ ! -f $(BUILD_DIR)/CMakeCache.txt ]; then \
		echo '$(CMAKE) -S . -B $(BUILD_DIR) -G "$(GENERATOR)" '"$$args"; \
		$(CMAKE) -S . -B $(BUILD_DIR) -G "$(GENERATOR)" $(CONFIGURE_ARGS) \
			&& printf '%s\n' "$$args" > $(STAMP); \
	elif [ "$$(cat $(STAMP) 2>/dev/null)" != "$$args" ]; then \
		echo '$(CMAKE) -S . -B $(BUILD_DIR) '"$$args"; \
		$(CMAKE) -S . -B $(BUILD_DIR) $(CONFIGURE_ARGS) \
			&& printf '%s\n' "$$args" > $(STAMP); \
	fi

# Run the configure step again, also when no argument changed.
configure:
	rm -f $(STAMP)
	@$(MAKE) --no-print-directory reconfigure-if-needed

# Build all, then install all components, or only the components on the
# command line. Stop if a name is not an install component.
install: all
	@for c in $(NAMES); do \
		grep -qs -- "STREQUAL \"$$c\"" $$(find $(BUILD_DIR) -name cmake_install.cmake) || { \
			echo "make install: \"$$c\" is not an install component."; \
			echo "Components: $$($(MAKE) -s --no-print-directory components | tr '\n' ' ')"; \
			exit 1; }; \
	done
ifeq ($(NAMES),)
	$(CMAKE) --install $(BUILD_DIR)
else
	@set -e; for c in $(NAMES); do \
		echo "$(CMAKE) --install $(BUILD_DIR) --component $$c"; \
		$(CMAKE) --install $(BUILD_DIR) --component $$c; \
	done
endif

# Build all, then run the tests.
test: all
	$(CTEST) --test-dir $(BUILD_DIR) --output-on-failure $(if $(JOBS),-j$(JOBS)) $(CTEST_ARGS)

# Show the names of the install components.
components: reconfigure-if-needed
	@find $(BUILD_DIR) -name cmake_install.cmake -exec \
		sed -n 's/.*CMAKE_INSTALL_COMPONENT STREQUAL "\([^"]*\)".*/\1/p' {} + \
		| sort -u

# Show the CMake targets.
targets: reconfigure-if-needed
	@$(CMAKE) --build $(BUILD_DIR) --target help

# Remove the build products. Keep the CMake cache.
clean:
	@if [ -f $(BUILD_DIR)/CMakeCache.txt ]; then \
		$(CMAKE) --build $(BUILD_DIR) --target clean; fi

# Remove the build directory.
distclean:
	rm -rf $(BUILD_DIR)

# Build one CMake target. After "install", a name is an install component:
# the install rule operates it, so this rule does nothing.
$(NAMES): reconfigure-if-needed
ifeq ($(INSTALL_GOAL),)
	$(CMAKE) --build $(BUILD_DIR) $(PARALLEL) --target $@
else
	@:
endif

# Make must not try to make this file again.
Makefile: ;
