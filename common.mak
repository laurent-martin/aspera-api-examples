ifeq ($(DIR_TOP),)
$(error DIR_TOP is not set. Please set this Makefile macro.)
endif
export DIR_TOP
# recipes use bash syntax (e.g. `source`), /bin/sh may be another shell (e.g. dash on Debian/Ubuntu)
SHELL := /bin/bash
GBL_FILE_PATHS=$(DIR_TOP)config/paths.yaml
# system temp folder, with a trailing slash: where the samples create the files of the daemon
SYS_DIR_TMP=$(patsubst %/,%,$(or $(TMPDIR),/tmp))/
# main folder for generated/downloaded files/temporary files
GBL_DIR_TMP=$(DIR_TOP)$(shell sed -n -e 's/^temp: //p' $(GBL_FILE_PATHS))/
# user's config file path
GBL_FILE_CONFIG=$(DIR_TOP)$(shell sed -n -e 's/^main_config: //p' $(GBL_FILE_PATHS))
# folder with architecture independent files from the Transfer Daemon SDK
SDK_DIR_EXAMPLES=$(DIR_TOP)$(shell sed -n -e 's/^sdk_samples: //p' < $(GBL_FILE_PATHS))/
# platform of the SDK (os-cpu), optional: by default, tools/get_sdk.sh detects the one of this computer
PLATFORM=$(shell sed -n -e 's/^ *platform: //p' $(GBL_FILE_CONFIG) 2> /dev/null)
# SDK executables
SDK_NAME_DAEMON=$(shell sed -n -e 's/^sdk_daemon: .*\///p' < $(GBL_FILE_PATHS))
SDK_FILE_DAEMON=$(DIR_TOP)$(shell sed -n -e 's/^sdk_daemon: //p' < $(GBL_FILE_PATHS))
# location of transfer.proto
SDK_FILE_PROTO=$(DIR_TOP)$(shell sed -n -e 's/^proto: //p' $(GBL_FILE_PATHS))
SDK_FILES_REQUIRED=$(SDK_FILE_DAEMON) $(SDK_FILE_PROTO)
# required files for running the samples
FILES_RUNTIME=$(GBL_FILE_CONFIG) $(SDK_FILES_REQUIRED)
# template configuration file
GBL_FILE_CONF_TMPL=$(DIR_TOP)config/config.tmpl
# file to transfer, for the recipe that runs a sample: <sample name>_<date>.txt
# the name is new each time: some servers refuse to replace a file (e.g. the demo server)
GBL_RUN_DATE:=$(shell date +%Y%m%d_%H%M%S)
GBL_FILE_SAMPLE=$(GBL_DIR_TMP)$(notdir $@)_$(GBL_RUN_DATE).txt
# folder for test flags
DIR_TESTED_FLAG=./.tested/
TEST_FLAGS=$(foreach var,$(TEST_CASES),$(DIR_TESTED_FLAG)$(var))
# folder of the data of the unit tests, used as main folder by the tests
DIR_TEST_DATA=$(DIR_TOP)app/test/
# first and last commands of the recipe that runs a sample: display its name, generate the file to transfer, set the flag
define SAMPLE_BEGIN
@echo "== Test: $(notdir $@) ==========================="
@date > $(GBL_FILE_SAMPLE)
endef
define SAMPLE_END
@mkdir -p $(DIR_TESTED_FLAG)
@touch $@
endef
.PHONY: all build test lint format clean clobber clean_flags clean_daemon list
# run the samples listed in TEST_CASES
all::
# compile all samples without running them
# build, test and lint are used by CI: no server and no configuration file required
build::
# run the unit tests of the helper classes
test::
# check the format and the code
lint::
# format the code
format::
# list of test cases
list:
	@echo "Test individual case with:"
	@for t in $(TEST_CASES) $(OTHER_SAMPLES);do echo "make $(DIR_TESTED_FLAG)$$t";done
# clean flags indicating test was run: force re-run of tests only
clean_flags::
	rm -f $(TEST_FLAGS)
# delete flags and compiled files
clean:: clean_flags
	rm -fr $(DIR_TESTED_FLAG)
# delete also installed dependencies and generated files: pristine state
clobber:: clean
# stop the daemons started by the samples of all languages, and delete their folders (configuration, output, logs)
# only the daemon of the samples (other instances of transferd may run on the system):
# compare the executable path exactly (pkill -f would also match the shell running this command)
clean_daemon:
	ps -A -o pid= -o command= | awk -v exe='$(SDK_FILE_DAEMON)' '{p = $$2; gsub("/+", "/", p)} p == exe {system("kill " $$1)}'
	rm -fr $(SYS_DIR_TMP)$(SDK_NAME_DAEMON).* $(SYS_DIR_TMP)$(SDK_NAME_DAEMON)_minimal.out
# config file info https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
# download the Transfer Daemon SDK if it is absent: an existing one is kept
$(SDK_FILE_DAEMON):
	$(DIR_TOP)tools/get_sdk.sh $(PLATFORM)
	@touch -c $(SDK_FILES_REQUIRED)
# the proto file comes with the daemon
$(SDK_FILE_PROTO): | $(SDK_FILE_DAEMON)
	@test -e $@ || { echo 'File not found: $@'; exit 1; }
# create the configuration file, and stop: it has no server address yet
# an existing file is never replaced, even with `make -B`
$(GBL_FILE_CONFIG):
	@if ! test -e $@; then \
	mkdir -p $$(dirname $@); \
	cp $(GBL_FILE_CONF_TMPL) $@; \
	echo '>>>> Edit the new file $@, then run the sample again: see section Quick start of README.md <<<<'; \
	exit 1; \
	fi
