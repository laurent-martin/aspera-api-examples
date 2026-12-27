DIR_TOP=$(realpath ../..)/
TEST_CASES=minimal server server_v2 server_download server_resume server_paths node node_v2 shares shares_download faspex5 faspex5_download faspex5_remote aoc aoc_files cos server_cmd
include $(DIR_TOP)common.mak
# location of sample code
SRC=src/
EXAMPLES=$(SRC)examples/
# file written by npm at the end of the installation of the dependencies
NODE_MODULES=node_modules/.package-lock.json
# files to check and format
JS_FILES=$(SRC) test eslint.config.js
# Run all samples
all:: $(TEST_FLAGS)
# Run one sample
$(DIR_TESTED_FLAG)%: $(EXAMPLES)%.js $(wildcard $(SRC)utils/*.js) $(NODE_MODULES) $(FILES_RUNTIME)
	$(SAMPLE_BEGIN)
	node $< $(GBL_FILE_SAMPLE)
	$(SAMPLE_END)
# no compilation: check the syntax
build:: $(NODE_MODULES)
	for f in $(EXAMPLES)*.js $(SRC)utils/*.js; do node --check $$f || exit 1; done
test:: $(NODE_MODULES)
	DIR_TOP=$(DIR_TEST_DATA) node --test
lint:: $(NODE_MODULES)
	npx eslint $(JS_FILES)
	npx prettier --check $(JS_FILES)
format:: $(NODE_MODULES)
	npx prettier --write $(JS_FILES)
	npx eslint --fix $(JS_FILES)
# install the dependencies, with the versions of package-lock.json
$(NODE_MODULES): package.json package-lock.json
	npm ci
	@touch $@
clobber::
	rm -fr node_modules
