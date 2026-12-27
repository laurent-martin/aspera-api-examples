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
# location of extracted Transfer Daemon SDK
SDK_DIR_RUNTIME=$(DIR_TOP)$(shell sed -n -e 's/^sdk_dir: //p' $(GBL_FILE_PATHS))/
# folder with architecture independent files from the Transfer Daemon SDK
SDK_DIR_EXAMPLES=$(DIR_TOP)$(shell sed -n -e 's/^sdk_samples: //p' < $(GBL_FILE_PATHS))/
# name of the current platform (os-cpu)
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
# sample file to transfer
GBL_FILE_SAMPLE=$(GBL_DIR_TMP)This_is_a_test.txt
# folder for test flags
DIR_TESTED_FLAG=./.tested/
TEST_FLAGS=$(foreach var,$(TEST_CASES),$(DIR_TESTED_FLAG)$(var))
# folder of the data of the unit tests, used as main folder by the tests
DIR_TEST_DATA=$(DIR_TOP)app/test/
# first and last commands of the recipe that runs a sample: display its name, set the flag
define SAMPLE_BEGIN
@echo "== Test: $(notdir $@) ==========================="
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
$(GBL_DIR_TMP).exists:
	mkdir -p $(GBL_DIR_TMP)
	touch $@
$(GBL_FILE_SAMPLE): $(GBL_DIR_TMP).exists
	@echo "Generating test file: $(GBL_FILE_SAMPLE)"
	date > $(GBL_FILE_SAMPLE)
	# dd if=/dev/zero of=$(GBL_FILE_SAMPLE) bs=1k count=3
# config file info https://developer.ibm.com/apis/catalog/aspera--aspera-transfer-sdk/Configuration%20File
# download and extract Transfer Daemon SDK
$(SDK_FILES_REQUIRED): $(GBL_DIR_TMP).exists
	echo $(SDK_FILES_REQUIRED)
	rm -fr $(SDK_DIR_RUNTIME)
	mkdir -p $(SDK_DIR_RUNTIME)
	$(DIR_TOP)tools/get_sdk.sh $(PLATFORM) $(GBL_DIR_TMP) $(SDK_DIR_RUNTIME) $(SDK_FILE_DAEMON)
	touch -c $(SDK_FILES_REQUIRED)
$(GBL_FILE_CONFIG):
	mkdir -p $$(dirname $@)
	cp $(GBL_FILE_CONF_TMPL) $@
	@echo 'Created file $@ using template $(GBL_FILE_CONF_TMPL), refer to README.md'
	@echo "\033[5m>>>> Edit and customize $@ <<<<\033[0m"
