# Zion-APU - developer entry points. Docker is the reproducible path; the host targets need
# cmake, a C++17 compiler, flatc + flatbuffers headers (or network access for FetchContent) and GoogleTest.
.DEFAULT_GOAL := all
JOBS ?= $(shell nproc)
BUILD ?= build
RPU_SIM ?= ../Zion-RPU/build/app/host/zion-rpu-sim
COMPOSE := docker compose -f docker/compose.yaml
CMAKE_FLAGS ?=

.PHONY: help build test e2e sanitize coverage lint format format-check cppcheck tidy schema-sync ipc-sync \
        aarch64 package clean docker-image docker-build docker-test docker-lint docker-aarch64 docker-shell

help: ## show this help
	@grep -E '^[a-z0-9-]+:.*##' $(MAKEFILE_LIST) | sed -E 's/:.*## /\t/' | column -t -s "$$(printf '\t')"

build: ## configure and build zion-apud / zion-apuctl (host)
	cmake -S . -B $(BUILD) -DZION_APU_BUILD_TESTS=ON $(CMAKE_FLAGS)
	cmake --build $(BUILD) -j$(JOBS)

test: build ## unit + integration tests (RPU_SIM=<zion-rpu-sim> also runs the end-to-end test)
	cmake -S . -B $(BUILD) -DZION_APU_RPU_SIM=$(abspath $(RPU_SIM)) >/dev/null
	ctest --test-dir $(BUILD) --output-on-failure -j$(JOBS)

e2e: build ## end-to-end test against the RPU simulator (build Zion-RPU first: make -C ../Zion-RPU build)
	cmake -S . -B $(BUILD) -DZION_APU_RPU_SIM=$(abspath $(RPU_SIM)) >/dev/null
	ctest --test-dir $(BUILD) -R e2e_sim --output-on-failure

sanitize: ## tests under AddressSanitizer + UBSan
	cmake -S . -B build-asan -DZION_APU_SANITIZE=ON -DZION_APU_BUILD_TESTS=ON $(CMAKE_FLAGS)
	cmake --build build-asan -j$(JOBS)
	ctest --test-dir build-asan --output-on-failure -j$(JOBS)

coverage: ## gcov coverage with an enforced line threshold (80 %)
	cmake -S . -B build-cov -DZION_APU_COVERAGE=ON -DZION_APU_BUILD_TESTS=ON $(CMAKE_FLAGS)
	cmake --build build-cov -j$(JOBS)
	ctest --test-dir build-cov -j$(JOBS)
	gcovr -r . --object-directory build-cov --filter 'lib/src/' --exclude-throw-branches \
	      --html-details build-cov/coverage.html --print-summary --fail-under-line 80

lint: format-check cppcheck tidy ## all static checks

format: ## apply clang-format
	find lib app test -type f \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format -i

format-check: ## fail if clang-format would change anything
	find lib app test -type f \( -name '*.cpp' -o -name '*.hpp' \) -print0 | xargs -0 clang-format --dry-run -Werror

cppcheck: ## cppcheck on library and apps
	cppcheck --enable=warning,style,performance,portability --std=c++17 --inline-suppr \
	  --suppress=missingIncludeSystem --suppress=unusedFunction --suppress=useStlAlgorithm \
	  --suppress=constParameterCallback --error-exitcode=1 -q -I lib/include lib/src app

tidy: build ## clang-tidy using the build's compile_commands.json
	run-clang-tidy -quiet -p $(BUILD) 'lib/src/.*\.cpp' 'app/.*\.cpp'

schema-sync: ## verify schema/zion_link.fbs matches Zion-RPU's copy
	./scripts/check-schema-sync.sh ../Zion-RPU/schema/zion_link.fbs

ipc-sync: ## verify lib/include/zion/apu/zp_proto.h matches Zion-RPU's copy
	./scripts/check-ipc-sync.sh ../Zion-RPU/lib/include/zion/rpu/zp_proto.h

aarch64: ## cross-build for the Cortex-A53 (needs aarch64-linux-gnu-g++, see scripts/build-aarch64.sh)
	./scripts/build-aarch64.sh

package: build ## .deb package of the host build (cpack)
	cd $(BUILD) && cpack -G DEB

clean: ## remove build directories
	rm -rf build build-asan build-cov build-aarch64

docker-image: ## build the dev container
	$(COMPOSE) build

docker-build: docker-image ## build inside the container (default reproducible path)
	$(COMPOSE) run --rm host make build

docker-test: docker-image ## sanitizer test run inside the container
	$(COMPOSE) run --rm host make sanitize

docker-lint: docker-image ## static checks inside the container
	$(COMPOSE) run --rm host make lint

docker-aarch64: docker-image ## aarch64 cross build inside the container
	$(COMPOSE) run --rm host make aarch64

docker-shell: docker-image ## shell in the dev container
	$(COMPOSE) run --rm host bash

# Default target: Docker build
all: docker-build

# Host prerequisites. Never uses sudo: Docker must already be installed and
# the current user must be in the docker group. Everything else (buildx,
# emulation, toolchains) is fetched through Docker into $$HOME.
.PHONY: setup docker-install
setup: docker-install ## Prepare host: Docker access, buildx, emulation (no sudo)
	@docker buildx version >/dev/null 2>&1 || { \
		echo "Installing docker buildx plugin into $$HOME/.docker/cli-plugins..."; \
		mkdir -p "$$HOME/.docker/cli-plugins" && \
		c=$$(docker create docker/buildx-bin /buildx) && \
		docker cp "$$c:/buildx" "$$HOME/.docker/cli-plugins/docker-buildx" && \
		docker rm "$$c" >/dev/null; }
	@docker compose version >/dev/null 2>&1 || { \
		echo "Installing docker compose plugin into $$HOME/.docker/cli-plugins..."; \
		mkdir -p "$$HOME/.docker/cli-plugins" && \
		c=$$(docker create docker/compose-bin /docker-compose) && \
		docker cp "$$c:/docker-compose" "$$HOME/.docker/cli-plugins/docker-compose" && \
		docker rm "$$c" >/dev/null; }
	@echo "Host is ready."

docker-install: ## Verify Docker is installed and usable without sudo
	@command -v docker >/dev/null 2>&1 || { echo "ERROR: Docker is not installed. Ask an admin to install it and add $$(id -un) to the docker group."; exit 1; }
	@docker info >/dev/null 2>&1 || { echo "ERROR: cannot reach the Docker daemon as $$(id -un). Add this user to the docker group."; exit 1; }

# Standard fleet target: run the same stages as .basecamp.yml locally.
.PHONY: ci
ci: ## Run the Basecamp pipeline stages locally (setup, build, test, lint)
	@./bootstrap.sh
