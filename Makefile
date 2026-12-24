SHELL := /bin/bash

# Disable built-in rules and variables
MAKEFLAGS += --no-builtin-rules
MAKEFLAGS += --no-builtin-variables

NETWORK := local

###########################################################################
# OS we're running on
ifeq ($(OS),Windows_NT)
	detected_OS := Windows
else
	detected_OS := $(shell sh -c 'uname 2>/dev/null || echo Unknown')
endif

ifeq ($(detected_OS),Darwin)	  # Mac OS X  (Intel)
	OS += macos
endif
ifeq ($(detected_OS),Linux)		  # Ubuntu
	OS += linux
endif

ifeq ($(detected_OS),Windows_NT)  # Windows (icpp supports it but you cannot run this Makefile)
	OS += windows_cannot_run_make
endif
ifeq ($(detected_OS),Unknown)     # Unknown
	OS += unknown
endif

###########################################################################
# didc, pinned with the sha256 of each release archive. The native tests in
# Candid text (MockIC::run_test_text) run it.
VERSION_DIDC := 0.6.2
DIDC_TARGET = $(shell echo "$$(uname -s)-$$(uname -m)" | sed -e 's/^Darwin-x86_64$$/x86_64-apple-darwin/' -e 's/^Darwin-arm64$$/aarch64-apple-darwin/' -e 's/^Linux-x86_64$$/x86_64-unknown-linux-gnu/' -e 's/^Linux-aarch64$$/aarch64-unknown-linux-gnu/')
DIDC_SHA256_x86_64-apple-darwin := f279437b1322843d682c5afd2d2722e740559ef764fc655c9a31b559ee754dec
DIDC_SHA256_aarch64-apple-darwin := 1c3f117e4273cbb10670c44c34e70a58599ec180bc814fb6e3346609d330771f
DIDC_SHA256_x86_64-unknown-linux-gnu := 9990d2646a2b023df50c8765fd34e43951ba947303d3ce9d06590b2d58e89469
DIDC_SHA256_aarch64-unknown-linux-gnu := e081ab7b406232e82078a00891b883f50a121c6e9da1848aade6bc1d34d49fc5
DIDC_SHA256 := $(DIDC_SHA256_$(DIDC_TARGET))
# version to install for clang
VERSION_CLANG := $(shell cat version_clang.txt)

###########################################################################
# Use some clang tools that come with wasi-sdk
#
# WASI_SDK_COMPILER_VERSION is read directly from the small version_wasi_sdk
# module (no transitive imports). WASI_SDK_COMPILER_ROOT is then constructed
# the same way config_default.py does it (~/.icpp/wasi-sdk/<version>).
#
# We deliberately do NOT import config_default for this — that module imports
# icpp_candid, which is not yet installed at the time `make install-python`
# parses the Makefile, and on CI runners where pip and python resolve to
# different interpreters (a system Python 3.14 at /Library/Frameworks vs the
# conda env's Python 3.13) it can stay broken even after install. Computing
# the path in pure Make keeps `make` self-bootstrapping.
WASI_SDK_COMPILER_VERSION := $(shell python -c "import sys; sys.path.append('src'); from src.icpp.version_wasi_sdk import __version__; print(__version__)")
WASI_SDK_COMPILER_ROOT := $(HOME)/.icpp/wasi-sdk/$(WASI_SDK_COMPILER_VERSION)
CLANG_FORMAT = $(WASI_SDK_COMPILER_ROOT)/bin/clang-format
CLANG_TIDY = $(WASI_SDK_COMPILER_ROOT)/bin/clang-tidy

.PHONY: summary
summary:
	@echo "-------------------------------------------------------------"
	@echo OS=$(OS)
	@echo VERSION_DIDC=$(VERSION_DIDC)
	@echo VERSION_CLANG=$(VERSION_CLANG)
	@echo WASI_SDK_COMPILER_VERSION=$(WASI_SDK_COMPILER_VERSION)
	@echo WASI_SDK_COMPILER_ROOT=$(WASI_SDK_COMPILER_ROOT)
	@echo CLANG_FORMAT=$(CLANG_FORMAT)
	@echo CLANG_TIDY=$(CLANG_TIDY)
	@echo "-------------------------------------------------------------"

###########################################################################
# CI/CD - Phony Makefile targets
#
# A sequential recipe, not a prerequisite list: with `make -j` prerequisites
# run in parallel, so the cheap checks would no longer gate the expensive
# ones and a broken build would still compile eight canisters before failing.
# The canister builds of one test run share one icpp-candid library folder
# (src/icpp/candid_library.py): the library is built once per set of compile
# flags and reused by every other canister. Safe because the sources do not
# change during a run. A folder the caller already set (CI) is used as is; else
# a fresh one per run, removed at the end.
define WITH_CANDID_LIBRARY_DIR
	@if [ -n "$$ICPP_CANDID_LIBRARY_DIR" ]; then $(1); else d=$$(mktemp -d); trap 'rm -rf "$$d"' EXIT; export ICPP_CANDID_LIBRARY_DIR="$$d"; $(1); fi
endef

.PHONY: all-tests
all-tests:
	$(MAKE) all-static
	$(MAKE) python-test
	$(call WITH_CANDID_LIBRARY_DIR,$(MAKE) all-canister-native && $(MAKE) all-canister-deploy-local-pytest)

# The quick variant CI runs on the Python versions that don't run all-tests:
# the C++ builds & canister tests don't depend on the Python version, the
# icpp CLI does. So: static checks, python tests, and the greet canister.
.PHONY: smoke-tests
smoke-tests:
	$(MAKE) all-static
	$(MAKE) python-test
	$(call WITH_CANDID_LIBRARY_DIR,python -m scripts.all_canister_native --canister greet && $(MAKE) all-canister-deploy-local-pytest CANISTERS=greet)
.PHONY: all-canister-deploy-local-pytest
# JOBS = how many canisters to build & test concurrently. Each canister has its
# own local network on an ephemeral port, so they do not collide. The default is
# cpu_count/4 (CI runners have 3-4 vCPU -> 1 job, i.e. serial), because
# icpp build-wasm is itself multi-threaded. Use JOBS=1 to force serial.
# CANISTERS = only these canisters (space separated); default: all.
JOBS ?=
CANISTERS ?=
all-canister-deploy-local-pytest: icpp-pro-test-identity
	@python -m scripts.all_canister_deploy_local_pytest $(if $(JOBS),--jobs $(JOBS),) $(foreach c,$(CANISTERS),--canister $(c))

# The identity the canisters are deployed with and the tests run as. It is
# named explicitly and passed to every icp command as `--identity`; the
# machine-wide active identity (`icp identity default`) is never read and never
# changed, so running the tests cannot disturb the identity you use for
# mainnet work - and nothing another process does to it can disturb a test run.
ICPP_PRO_TEST_IDENTITY ?= icpp-pro-testing
export ICPP_PRO_TEST_IDENTITY

# `icp identity principal` exits non-zero for an unknown name, which is an
# exact check. Grepping `icp identity list` is not: its lines carry the
# principal too, and `grep -w` treats `-` as a word boundary, so a name like
# `icpp-pro-testing-old` would match `icpp-pro-testing`.
# `icp identity new` prints the seed phrase on stdout, which would land in the
# public CI logs: drop stdout and keep stderr (warnings and errors).
.PHONY: icpp-pro-test-identity
icpp-pro-test-identity:
	@icp identity principal --identity "$(ICPP_PRO_TEST_IDENTITY)" >/dev/null 2>&1 || \
	  icp identity new "$(ICPP_PRO_TEST_IDENTITY)" --storage plaintext >/dev/null

# The identity to deploy to mainnet as. It must control the greet canister.
# Read from `.icp-identity`, which is per developer and never committed. Override
# with `make greet-deploy-ic IDENTITY=foo`. This is NOT the test identity above.
# ("\043" is octal for the comment character: a literal one here would start
#  a Makefile comment and swallow the rest of the $(shell ...) call.)
IDENTITY ?= $(shell awk 'NF && substr($$1,1,1) != "\043" {print $$1; exit}' .icp-identity 2>/dev/null)

# Fail early and clearly rather than letting `icp deploy --identity ""` run.
.PHONY: require-identity
require-identity:
	@test -n "$(IDENTITY)" || { \
	  echo "ERROR: no deploy identity configured."; \
	  echo "Put the name of your IC identity on a line in .icp-identity"; \
	  echo "(the file is git-ignored). Your identities:"; \
	  icp identity list 2>/dev/null | sed 's/^/    /'; \
	  exit 1; }

# WASM = a greet.wasm that CI built, with its greet.wasm.sha256 next to it (the
# `greet-wasm` artifact of cicd-ubuntu; see README-release-guide.md). It is
# deployed after its sha256 is checked, and the canister must then run exactly
# that wasm. Without WASM, the wasm is built here.
WASM ?=
.PHONY: greet-deploy-ic
greet-deploy-ic: require-identity
ifneq ($(WASM),)
	python scripts/deploy_wasm.py --canister-dir src/icpp/canisters/greet --canister greet --wasm "$(WASM)" --environment ic --identity "$(IDENTITY)"
else
	cd src/icpp/canisters/greet && icpp build-wasm && icp deploy --environment ic --yes --identity $(IDENTITY)
endif

.PHONY: all-canister-native
# The native tests run under a memory guard (icpp run-native): a bug that
# allocates without limit fails the run with an ERROR, instead of filling the
# host's memory. A healthy run of the test canisters peaks at 14 MiB (arm64,
# 2026-10-22).
NATIVE_MAX_GB ?= 0.5

all-canister-native:
	@python -m scripts.all_canister_native --max-gb $(NATIVE_MAX_GB)

###########################################################################
# Multi-repo ceremonies - see README-feature-guide.md
#
# The sibling repos live next to icpp-pro, as prescribed by
# README-contributors-guide.md. Override when your layout differs, e.g.
# `make siblings-verify-docs SIBLING_ICPP_DOCS=~/work/icpp-docs`.
SIBLING_ICPP_DEMOS ?= ../icpp-demos
SIBLING_ICPP_DOCS ?= ../icpp-docs
SIBLING_LLAMA_CPP_CANISTER ?= ../llama_cpp_canister

# Fuzzes icpp-candid's decoder & encoder with libFuzzer, under ASan & UBSan (scripts/fuzz.py).
# fuzz-replay runs every seed & regression once (CI); fuzz runs each target for
# FUZZ_SECONDS. On a Mac, libFuzzer needs `brew install llvm`.
# FUZZ_ARGS=--private, as in CI: see scripts/fuzz.py.
FUZZ_SECONDS ?= 60
FUZZ_ARGS ?=
.PHONY: fuzz-replay fuzz
fuzz-replay:
	@python -m scripts.fuzz replay $(FUZZ_ARGS)

fuzz:
	@python -m scripts.fuzz run --seconds $(FUZZ_SECONDS) $(FUZZ_ARGS)

# Verifies version & linter pins are in sync across all the repos. Fetches the
# sibling clones and reads their origin/main.
.PHONY: check-sibling-pins
check-sibling-pins:
	@python -m scripts.check_sibling_pins

# icpp-candid's decoder reads the untrusted message only through its two
# bounds-checked readers
.PHONY: check-decoder-reads
check-decoder-reads:
	@python -m scripts.check_decoder_reads

# Backward-compatibility gate: a canister built & deployed with the released
# icpp-pro must upgrade in place to a build from this dev tree, state intact.
# CI runs the targets below, all but upgrade-test-llama, in the legs of
# cicd-ubuntu's `upgrade` job; run one here only to debug its leg. Never two
# at once: each stops and cleans a project-local network, and both
# canister_upgrade runs share one.

# The released wasm's canister_pre_upgrade runs on a real replica here - the
# one path all-tests' dev->dev upgrade cannot cover. Needs a release >= 6.1.0.
.PHONY: upgrade-test-canister-upgrade
upgrade-test-canister-upgrade: icpp-pro-test-identity
	@python -m scripts.upgrade_test --canister-dir test/canisters/canister_upgrade --pytest-before "pytest -vv --network=local test/test_apis.py" --pytest-after "pytest -vv --network=local test/test_after_upgrade.py"

# The same, from 7.0.0rc2, the last release on stable-fs 0.5.1: its files have
# 4 KiB V1 chunks, which a release on stable-fs >= 0.13 never writes. Guards
# https://github.com/wasm-forge/stable-fs/issues/27 (fixed in stable-fs 0.13.1)
.PHONY: upgrade-test-canister-upgrade-from-rc2
upgrade-test-canister-upgrade-from-rc2: icpp-pro-test-identity
	@python -m scripts.upgrade_test --canister-dir test/canisters/canister_upgrade --released-version 7.0.0rc2 --pytest-before "pytest -vv --network=local test/test_apis.py" --pytest-after "pytest -vv --network=local test/test_after_upgrade.py"

.PHONY: upgrade-test-demos-files
upgrade-test-demos-files: icpp-pro-test-identity
	@python -m scripts.upgrade_test

# Same gate against the heaviest downstream consumer: build & deploy
# llama_cpp_canister with the released icpp-pro, run its model-free API
# suite, upgrade in place with the dev tree, run the suite again.
# (Model-level verification stays with llama's own docker/CI path.)
# Prerequisite: `make install-python-w-llama_cpp_canister` - the pytest
# phases run in the dev environment, which needs llama's deps.
.PHONY: upgrade-test-llama
upgrade-test-llama: icpp-pro-test-identity
	$(MAKE) -C $(SIBLING_LLAMA_CPP_CANISTER) build-info-cpp-wasm
	@python -m scripts.upgrade_test --canister-dir $(SIBLING_LLAMA_CPP_CANISTER) --pytest-before "pytest -vv --network=local test/test_canister_functions.py" --pytest-after "pytest -vv --network=local test/test_canister_functions.py"

# Sibling verification runs whatever `icpp` is on the PATH, so it only means
# something when that is this working tree. See scripts/verify_dev_install.py.
.PHONY: verify-dev-install
verify-dev-install:
	@python -m scripts.verify_dev_install

# No CI job runs this target: together the three legs start dozens of clang
# processes and a local network per demo canister, too heavy for one machine.
# CI runs the docs and demos legs as separate jobs of siblings-verify.yml; the
# llama leg is not in CI yet (README-feature-guide.md, Ceremony 4). The docs
# build, the demos suite and the llama_cpp_canister native tests are
# independent, so they run in parallel.
.PHONY: siblings-verify-api
siblings-verify-api:
	$(MAKE) -j3 siblings-verify-docs siblings-verify-demos siblings-verify-llama

# Each step writes its output to its own log, so the parallel steps do not
# interleave (make 3.81, the macOS default, has no --output-sync). A failed
# step prints the end of its log.
SIBLINGS_LOG_DIR ?= .siblings-verify-logs

# $(call sibling_step,<name>,<repo dir>,<make targets>)
define sibling_step
	@mkdir -p $(SIBLINGS_LOG_DIR)
	@echo ">>>> $(1): started, log in $(SIBLINGS_LOG_DIR)/$(1).log"
	@$(MAKE) -C $(2) $(3) > $(SIBLINGS_LOG_DIR)/$(1).log 2>&1 \
	  && echo ">>>> $(1): passed" \
	  || { echo ">>>> $(1): FAILED, the end of $(SIBLINGS_LOG_DIR)/$(1).log:"; \
	       tail -n 40 $(SIBLINGS_LOG_DIR)/$(1).log; exit 1; }
endef

.PHONY: siblings-verify-docs siblings-verify-demos siblings-verify-llama
siblings-verify-docs: verify-dev-install
	$(call sibling_step,icpp-docs,$(SIBLING_ICPP_DOCS),mkdocs-build)

siblings-verify-demos: verify-dev-install
	$(call sibling_step,icpp-demos,$(SIBLING_ICPP_DEMOS),all-tests)

siblings-verify-llama: verify-dev-install
	$(call sibling_step,llama_cpp_canister,$(SIBLING_LLAMA_CPP_CANISTER),test-llm-native)

# Everything above plus the wasm-hash-sensitive llama_cpp_canister docker
# build & prebuilt-wasm test (heavy: docker + models, hours). At release time
# llama_cpp_canister's own release process runs its docker leg against the
# published icpp-pro.
.PHONY: siblings-verify-full
siblings-verify-full: siblings-verify-api
	$(MAKE) -C $(SIBLING_LLAMA_CPP_CANISTER) docker-build-wasm test-llm-wasm-prebuilt

.PHONY: all-static
all-static: \
	cpp-format cpp-lint \
	python-format python-lint python-type \
	check-decoder-reads
	
CPP_AND_H_FILES = $(shell ls \
icpp-candid/src/icpp_candid/*/*.cpp icpp-candid/src/icpp_candid/*/*.h \
src/icpp/ic/*/*.cpp src/icpp/ic/*/*.h \
src/icpp/canisters/*/src/*.cpp src/icpp/canisters/*/src/*.h \
src/icpp/canisters/*/native/*.cpp src/icpp/canisters/*/native/*.h \
test/canisters/*/src/*.cpp test/canisters/*/src/*.h \
test/canisters/*/native/*.cpp test/canisters/*/native/*.h \
test/fuzz/*.cpp test/fuzz/*.h)

.PHONY: cpp-format
cpp-format:
	@echo "---"
	@echo "cpp-format"
	$(CLANG_FORMAT) --style=file --verbose -i $(CPP_AND_H_FILES)

.PHONY: cpp-lint
cpp-lint:
	@echo "---"
	@echo "cpp-lint"
	@echo "TO IMPLEMENT with clang-tidy"

.PHONY: icp-canisters-of-project-local
icp-canisters-of-project-local:
	@$(eval CANISTER_CANDID_UI_LOCAL := $(shell icp network status --environment local --json | python -c "import json,sys; print(json.load(sys.stdin)['candid_ui_principal'])"))
	@$(eval CANISTER := $(shell icp canister status $(CANISTER_NAME) --environment local --json | python -c "import json,sys; print(json.load(sys.stdin)['id'])"))
	@$(eval GATEWAY_URL := $(shell icp network status --environment local --json | python -c "import json,sys; print(json.load(sys.stdin)['gateway_url'].rstrip('/'))"))

	@echo '-------------------------------------------------'
	@echo "ENVIRONMENT        : local"
	@echo "Candid UI canister : $(CANISTER_CANDID_UI_LOCAL)"
	@echo "canister           : $(CANISTER)"
	@echo '-------------------------------------------------'
	@echo 'View in browser at:'
	@echo  "Candid UI of canister : $(GATEWAY_URL)?canisterId=$(CANISTER_CANDID_UI_LOCAL)&id=$(CANISTER)"

.PHONY: icp-canister-call
icp-canister-call:
	@icp canister call $(CANISTER_NAME) $(CANISTER_METHOD) $(CANISTER_ARGUMENT) --environment $(NETWORK) --output $(CANISTER_OUTPUT) --args-format $(CANISTER_INPUT)

# icp-cli networks are project-local, so run these from a canister directory
.PHONY: icp-start-local
icp-start-local:
	-@icp network stop
	@rm -rf .icp/cache
	@icp network start

.PHONY: icp-stop-local
icp-stop-local:
	@icp network stop

.PHONY: clean-icp
clean-icp:
	rm -rf $(shell find . -name '.icp' -type d)

.PHONY: clean-build
clean-build:
	rm -rf build build-native build-native-unit
	rm -rf $(shell find ./src -name 'build' -type d)
	rm -rf $(shell find ./tests -name 'build' -type d)
	
.PHONY: python-clean
python-clean:
	find . -name '*.pyc' -exec rm -f {} +
	find . -name '*.pyo' -exec rm -f {} +
	find . -name '*~' -exec rm -f  {} +

PYTHON_DIRS ?= test src/icpp scripts

.PHONY: python-format
python-format:
	@echo "---"
	@echo "python-format"
	python -m black $(PYTHON_DIRS)

.PHONY: python-lint
python-lint:
	@echo "---"
	@echo "python-lint"
	python -m pylint --jobs=0 --rcfile=.pylintrc $(PYTHON_DIRS)

# The fast signal: unit tests that need no canister build. Deliberately
# ordered before the build/deploy stages in all-tests, so a broken wiring
# fails in seconds instead of after every canister has been compiled.
.PHONY: python-test
python-test:
	@echo "---"
	@echo "python-test"
	python -m pytest test/unit

.PHONY: python-type
python-type:
	@echo "---"
	@echo "python-type"
	python -m mypy --config-file .mypy.ini --show-column-numbers --strict $(PYTHON_DIRS)


###########################################################################
# Toolchain installation for .github/workflows

# Note for clang++
# This command does not contain latest LLVM version that ships with wasi-sdk
# sudo apt-get update && sudo apt-get install clang-$(VERSION_CLANG)

.PHONY: install-clang-ubuntu
install-clang-ubuntu:
	@echo "Installing clang-$(VERSION_CLANG) compiler"
	# sudo apt-get remove python3-lldb-14
	wget https://apt.llvm.org/llvm.sh
	chmod +x llvm.sh
	echo | sudo ./llvm.sh $(VERSION_CLANG)
	rm llvm.sh

	@echo "Creating soft links for compiler executables"
	sudo ln --force -s /usr/bin/clang-$(VERSION_CLANG) /usr/bin/clang
	sudo ln --force -s /usr/bin/clang++-$(VERSION_CLANG) /usr/bin/clang++


# icp-cli is the successor of the deprecated dfx.
# It is distributed as an npm package & needs >= 1.2.0
# icp-cli 1.9.0 dropped macOS on Intel: no npm package for darwin-x64. There,
# install the last release that has one, 1.8.0. npm picks the package by the
# platform of node, so that is what decides
ICP_CLI_PACKAGE = @icp-sdk/icp-cli$(if $(filter darwin-x64,$(shell node -p 'process.platform + "-" + process.arch' 2>/dev/null)),@1.8.0,)
.PHONY: install-icp
install-icp:
	npm install -g $(ICP_CLI_PACKAGE)

.PHONY: install-didc
install-didc:
	@test -n "$(DIDC_SHA256)" || { echo "ERROR: no pinned didc for $(DIDC_TARGET)"; exit 1; }
	@echo "Installing didc $(VERSION_DIDC) for $(DIDC_TARGET) ..."
	@tmp=$$(mktemp -d) && trap 'rm -rf "$$tmp"' EXIT && \
	  curl -fsSL -o "$$tmp/didc.tar.xz" https://github.com/dfinity/candid/releases/download/didc-v$(VERSION_DIDC)/didc-$(DIDC_TARGET).tar.xz && \
	  echo "$(DIDC_SHA256)  $$tmp/didc.tar.xz" | shasum -a 256 -c - && \
	  tar -xf "$$tmp/didc.tar.xz" -C "$$tmp" && \
	  sudo mkdir -p /usr/local/bin && \
	  sudo install -m 755 "$$tmp/didc-$(DIDC_TARGET)/didc" /usr/local/bin/didc
	@test "$$(command -v didc)" -ef /usr/local/bin/didc || { echo "ERROR: the PATH finds didc at '$$(command -v didc)', not at /usr/local/bin/didc"; exit 1; }
	didc --version

.PHONY: install-jp-ubuntu
install-jp-ubuntu:
	sudo apt-get update && sudo apt-get install -y jp

.PHONY: install-jp-mac
install-jp-mac:
	brew install jp

.PHONY: install-homebrew-mac
install-homebrew-mac:
	@command -v brew >/dev/null || /bin/bash -c "$$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"

# On a volume without extended attributes (e.g. exFAT), macOS writes an
# AppleDouble file `._<name>.egg-info` next to the egg-info folder of an
# editable install. pip reads it as package metadata, and the pip that ensurepip
# bundles then fails with a UnicodeDecodeError. Every install writes them again.
.PHONY: clean-appledouble-egg-info
clean-appledouble-egg-info:
	@rm -f src/._*.egg-info icpp-candid/src/._*.egg-info

# Bootstrapping pip is its own target because the install-python-w-* targets
# must install a sibling's requirements BEFORE the editable installs, and that
# needs a working pip first.
.PHONY: install-python-bootstrap
install-python-bootstrap: clean-appledouble-egg-info
	python -m ensurepip --upgrade
	python -m pip install --upgrade pip

.PHONY: install-python
install-python: clean-appledouble-egg-info
	# Use `python -m pip` rather than `pip`. On GitHub macOS runners the
	# bare `pip` can resolve to a system Python framework (e.g.
	# /Library/Frameworks/Python.framework/.../pip for Python 3.14) while
	# `python` is the conda env's interpreter — installs land in the wrong
	# site-packages and `import icpp_candid` later fails. `python -m pip`
	# is always the active interpreter's pip.
	#
	# `ensurepip` first: conda envs created via setup-miniconda with
	# channel-priority=strict do NOT include pip by default, so the very
	# first `python -m pip` would fail with "No module named pip".
	# ensurepip is stdlib (no network) and bootstraps the bundled pip.
	python -m ensurepip --upgrade
	python -m pip install --upgrade pip
	cd icpp-candid && rm -rf src/*.egg-info && python -m pip install -e ".[dev]"
	rm -rf src/*.egg-info
	python -m pip install -e ".[dev]"

.PHONY: install-python-w-demos
install-python-w-demos:
	# Order matters. icpp-demos pins `icpp-pro>=X.Y.Z` from PyPI.
	# Installing it FIRST and letting the editable install overwrite it is what
	# keeps `icpp` pointing at this working tree; the other order leaves the
	# released wheel in place and every sibling verification then silently
	# tests the RELEASED icpp-pro instead of the code being developed.
	$(MAKE) install-python-bootstrap
	cd ../icpp-demos && python -m pip install -r requirements.txt
	$(MAKE) install-python
	$(MAKE) verify-dev-install


.PHONY: install-python-w-llama_cpp_canister
install-python-w-llama_cpp_canister:
	# Order matters. llama pins `icpp-pro==X.Y.Z` EXACTLY, so pip downgrades the dev tree to
	# that released version unless the two happen to match.
	# Installing it FIRST and letting the editable install overwrite it is what
	# keeps `icpp` pointing at this working tree; the other order leaves the
	# released wheel in place and every sibling verification then silently
	# tests the RELEASED icpp-pro instead of the code being developed.
	$(MAKE) install-python-bootstrap
	cd ../llama_cpp_canister && python -m pip install -r requirements.txt
	$(MAKE) install-python
	$(MAKE) verify-dev-install

# .PHONY:install-rust
# install-rust:
# 	@echo "Installing rust"
# 	curl https://sh.rustup.rs -sSf | sh -s -- -y
# 	@echo "Installing ic-cdk-optimizer"
# 	cargo install ic-cdk-optimizer

.PHONY: install-wabt
install-wabt:
	sudo apt-get update && sudo apt-get install wabt

###########################################################################
# Building the pypi package.
#
# Publishing is CI-only: pushing a `vX.Y.Z` tag runs .github/workflows/
# release.yml, which builds and publishes to PyPI with trusted publishing
# (OIDC). There is no API token, no .pypirc and no upload target here - see
# README-release-guide.md.
.PHONY: pypi-build
pypi-build:
	rm -rf dist
	python -m build

.PHONY: pypi-install
pypi-install:
	python -m pip install icpp-pro
