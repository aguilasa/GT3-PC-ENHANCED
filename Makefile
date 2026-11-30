# Linux build and play shortcuts (32-bit x86 / i686, see README.md "Linux").
#
#   make play                      build what changed, then start the game
#   make install ISO=<image.iso>   install the game files from a disc image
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

BUILD_DIR ?= build-linux
IMAGE     ?= gt3pc-linux-build
GT3_DATA  ?=
ISO       ?=
TO        ?=
ARGS      ?=

BIN := $(BUILD_DIR)/bin

DOCKER_RUN = docker run --rm --user "$$(id -u):$$(id -g)" -e HOME=/tmp \
	-e GT3PC_BUILD_DIR="$(abspath $(BUILD_DIR))" \
	-v "$(CURDIR):$(CURDIR)" -w "$(CURDIR)" $(IMAGE)

.DEFAULT_GOAL := help
.PHONY: help image build play run install clean

help:
	@echo "make play                      build what changed, then start the game"
	@echo "make run                       start the game without building"
	@echo "make build                     build gt3pc and gt3launcher into $(BIN)"
	@echo "make install ISO=<image.iso>   install the game files [TO=<folder>]"
	@echo "make image                     (re)build the Docker build image"
	@echo "make clean                     remove $(BUILD_DIR)"
	@echo
	@echo "GT3_DATA=<.../data_US> points the game at installed files; ARGS=... adds gt3pc options."

image:
	docker build -t $(IMAGE) -f scripts/linux-build.Dockerfile scripts

build: image
	$(DOCKER_RUN) scripts/build-linux.sh

play: build run

run:
	@test -x $(BIN)/gt3pc || { echo "no $(BIN)/gt3pc: run 'make build' first" >&2; exit 1; }
	$(BIN)/gt3pc $(if $(GT3_DATA),--data "$(GT3_DATA)") $(ARGS)

install:
	@test -n "$(ISO)" || { echo "usage: make install ISO=<image.iso> [TO=<folder>]" >&2; exit 1; }
	@test -x $(BIN)/gt3launcher || { echo "no $(BIN)/gt3launcher: run 'make build' first" >&2; exit 1; }
	$(BIN)/gt3launcher --install "$(ISO)" $(if $(TO),--to "$(TO)")

clean:
	rm -rf -- "$(BUILD_DIR)"
