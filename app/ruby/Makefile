DIR_TOP=$(realpath ../..)/
TEST_CASES=minimal server server_v2 server_download server_resume server_paths node node_v2 shares shares_download faspex5 faspex5_download faspex5_remote aoc aoc_files
include $(DIR_TOP)common.mak
# location of sample code
SRC=src/
EXAMPLES=$(SRC)examples/
# folder of the gRPC stub code
RB_GRPC_GEN_DIR=$(SRC)grpc_aspera/
RB_GRPC_SRCS=$(addprefix $(RB_GRPC_GEN_DIR),transferd_pb.rb transferd_services_pb.rb)
# stub code provided in the SDK
RB_GRPC_SDK_DIR=$(SDK_DIR_EXAMPLES)ruby/lib/
# comment out this line to use the stub code provided in the SDK, instead of generating it
RB_GRPC_SDK_DIR=
# flag: gems installed with the versions of Gemfile.lock
GEMS_FLAG=.gems_installed
# Run all samples
all:: $(TEST_FLAGS)
# Run one sample
$(DIR_TESTED_FLAG)%: $(EXAMPLES)%.rb $(wildcard $(SRC)utils/*.rb) $(RB_GRPC_SRCS) $(FILES_RUNTIME)
	$(SAMPLE_BEGIN)
	bundle exec ruby $< $(GBL_FILE_SAMPLE)
	$(SAMPLE_END)
build:: $(RB_GRPC_SRCS)
	set -e; for f in $(SRC)utils/*.rb $(EXAMPLES)*.rb; do bundle exec ruby -c $$f > /dev/null; done
test:: $(RB_GRPC_SRCS)
	DIR_TOP=$(DIR_TEST_DATA) bundle exec ruby test/test_utils.rb
lint:: $(GEMS_FLAG)
	bundle exec rubocop
format:: $(GEMS_FLAG)
	bundle exec rubocop --autocorrect
# install the dependencies
$(GEMS_FLAG): Gemfile Gemfile.lock
	bundle install
	@touch $@
ifeq ($(RB_GRPC_SDK_DIR),)
# generate the stub code: https://grpc.io/docs/languages/ruby/quickstart/
$(RB_GRPC_SRCS): $(SDK_FILE_PROTO) $(GEMS_FLAG)
	@echo "Generating stub code from $(SDK_FILE_PROTO)"
	mkdir -p $(RB_GRPC_GEN_DIR)
	bundle exec grpc_tools_ruby_protoc \
	  --ruby_out=$(RB_GRPC_GEN_DIR) \
	  --grpc_out=$(RB_GRPC_GEN_DIR) \
	  --proto_path=$(dir $(SDK_FILE_PROTO)) \
	  $(SDK_FILE_PROTO)
else
# copy the stub code from the SDK
$(RB_GRPC_SRCS): $(SDK_FILE_PROTO) $(GEMS_FLAG)
	@echo "Copying stub code from $(RB_GRPC_SDK_DIR)"
	mkdir -p $(RB_GRPC_GEN_DIR)
	cp $(addprefix $(RB_GRPC_SDK_DIR),$(notdir $(RB_GRPC_SRCS))) $(RB_GRPC_GEN_DIR)
endif
clobber::
	rm -fr $(GEMS_FLAG) $(RB_GRPC_GEN_DIR)
