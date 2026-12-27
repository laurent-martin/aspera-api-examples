DIR_TOP=$(realpath ../..)/
TEST_CASES=Minimal Server ServerV2 ServerDownload ServerResume ServerPaths Node NodeV2 Shares SharesDownload Faspex5 Faspex5Download Faspex5Remote Aoc AocFiles Cos ServerPersistent ServerStream
include $(DIR_TOP)common.mak
# location of sample code
SRC=src/main/java/
EXAMPLES=$(SRC)examples/
# same as in settings.gradle
PROJECT_NAME=java_samples
# get version from build.gradle
PROJECT_VERSION=$(shell sed -nEe 's/^version.*"([^"]*)".*/\1/p' build.gradle)
# jar with all samples and their dependencies
SAMPLE_JAR=build/libs/$(PROJECT_NAME)-$(PROJECT_VERSION)-all.jar
# the stub code is generated from the proto file of the SDK
GRADLE=gradle -Pproto_dir=$(dir $(SDK_FILE_PROTO))
# Run all samples
all:: $(TEST_FLAGS)
# Run one sample
$(DIR_TESTED_FLAG)%: $(EXAMPLES)%.java $(SAMPLE_JAR) $(FILES_RUNTIME)
	$(SAMPLE_BEGIN)
	java -cp $(SAMPLE_JAR) examples.$(notdir $@) $(GBL_FILE_SAMPLE)
	$(SAMPLE_END)
build:: $(SAMPLE_JAR)
test:: $(SDK_FILE_PROTO)
	DIR_TOP=$(DIR_TEST_DATA) $(GRADLE) test
# the compiler also checks the code and its documentation: see build.gradle
lint:: $(SDK_FILE_PROTO)
	$(GRADLE) spotlessCheck testClasses
format::
	$(GRADLE) spotlessApply
# generate the stub code, compile the samples, and create the jar with the dependencies
$(SAMPLE_JAR): $(shell find $(SRC) -name '*.java') build.gradle settings.gradle $(SDK_FILE_PROTO)
	$(GRADLE) shadowJar
	@touch $@
clean::
	rm -fr build bin
clobber::
	rm -fr .gradle
