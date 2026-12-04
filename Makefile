# Linux build and play shortcuts (32-bit x86 / i686, see README.md "Linux").
#
#   make play                      build what changed, then start the game
#   make install ISO=<image.iso>   install the game files from a disc image
#
# build, run, play and install use the main branch's code.  On main they work
# in the clone, as they always did; on another branch they work in a separate
# worktree of main (MAIN_WT, detached at main's tip and moved to it by each
# build), so the branch, its uncommitted changes and build-linux are left
# alone (scripts/make-main.sh).  build-here, run-here and play-here use the
# current branch's code instead.
#
# The build runs in the Ubuntu 24.04 container of scripts/linux-build.Dockerfile
# (Docker needed); the game runs on the host. Windows builds do not use this file.
#
# Variables (on the command line or in the environment):
#   GT3_DATA   installed game files (.../data_US); empty: the game looks next to
#              gt3pc, or in $GT3PC_HOME / ~/.local/share/gt3pc
#   ISO        disc image for "make install"
#   TO         folder for "make install" (default: next to gt3pc)
#   ARGS       extra arguments for gt3pc
#   BUILD_DIR  build folder (default build-linux)
#   MAIN_BRANCH  branch whose code build/run/play use (default main)
#   MAIN_WT    its worktree when another branch is checked out
#              (default: the clone's folder with "-main" appended)

BUILD_DIR ?= build-linux
IMAGE     ?= gt3pc-linux-build
GT3_DATA  ?=
ISO       ?=
TO        ?=
ARGS      ?=
MAIN_BRANCH ?= main
MAIN_WT   ?= $(CURDIR)-main

BIN := $(BUILD_DIR)/bin

DOCKER_RUN = docker run --rm --user "$$(id -u):$$(id -g)" -e HOME=/tmp \
	-e GT3PC_BUILD_DIR="$(abspath $(BUILD_DIR))" \
	-v "$(CURDIR):$(CURDIR)" -w "$(CURDIR)" $(IMAGE)

# The folder of the main branch's code (the clone, or its worktree; prints the
# reason and fails when there is none).  "prepare" also creates the worktree
# or moves it to the branch's tip.
MAIN_DIR = scripts/make-main.sh $(1) "$(MAIN_BRANCH)" "$(MAIN_WT)"
# In the worktree the game keeps the clone's settings, saves and installed
# files: GT3PC_HOME, when it is not set, is the clone's $(BIN).
MAIN_ENV = if [ "$$dir" != "$(CURDIR)" ] && [ -z "$${GT3PC_HOME:-}" ]; then \
	export GT3PC_HOME="$(abspath $(BIN))"; fi

.DEFAULT_GOAL := help
.PHONY: help image build run play build-here run-here play-here install clean clean-main

help:
	@echo "make play                      build what changed on $(MAIN_BRANCH), then start the game"
	@echo "make run                       start $(MAIN_BRANCH)'s game without building"
	@echo "make build                     build $(MAIN_BRANCH)'s gt3pc and gt3launcher"
	@echo "make play-here, run-here, build-here   the same with the current branch's code"
	@echo "make install ISO=<image.iso>   install the game files [TO=<folder>]"
	@echo "make image                     (re)build the Docker build image"
	@echo "make clean                     remove $(BUILD_DIR)"
	@echo "make clean-main                remove the worktree of $(MAIN_BRANCH)"
	@echo
	@echo "On a branch other than $(MAIN_BRANCH), build/run/play use its worktree $(MAIN_WT)."
	@echo "GT3_DATA=<.../data_US> points the game at installed files; ARGS=... adds gt3pc options."

image:
	docker build -t $(IMAGE) -f scripts/linux-build.Dockerfile scripts

build:
	@dir=$$($(call MAIN_DIR,prepare)) || exit 1; \
	$(MAKE) --no-print-directory -C "$$dir" build-here

run:
	@dir=$$($(call MAIN_DIR,where)) || exit 1; $(MAIN_ENV); \
	$(MAKE) --no-print-directory -C "$$dir" run-here

play: build
	@$(MAKE) --no-print-directory run

build-here: image
	$(DOCKER_RUN) scripts/build-linux.sh

play-here: build-here
	@$(MAKE) --no-print-directory run-here

run-here:
	@test -x $(BIN)/gt3pc || { echo "no $(CURDIR)/$(BIN)/gt3pc: run 'make build' first" >&2; exit 1; }
	$(BIN)/gt3pc $(if $(GT3_DATA),--data "$(GT3_DATA)") $(ARGS)

install:
	@test -n "$(ISO)" || { echo "usage: make install ISO=<image.iso> [TO=<folder>]" >&2; exit 1; }
	@dir=$$($(call MAIN_DIR,where)) || exit 1; $(MAIN_ENV); \
	test -x "$$dir/$(BIN)/gt3launcher" || { echo "no $$dir/$(BIN)/gt3launcher: run 'make build' first" >&2; exit 1; }; \
	to="$(TO)"; if [ -z "$$to" ] && [ "$$dir" != "$(CURDIR)" ]; then to="$(abspath $(BIN))"; fi; \
	set -x; "$$dir/$(BIN)/gt3launcher" --install "$(ISO)" $${to:+--to "$$to"}

clean:
	rm -rf -- "$(BUILD_DIR)"

clean-main:
	scripts/make-main.sh remove "$(MAIN_BRANCH)" "$(MAIN_WT)"
