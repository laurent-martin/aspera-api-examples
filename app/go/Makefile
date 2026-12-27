DIR_TOP=$(realpath ../..)/
TEST_CASES=minimal server server_v2 server_download server_resume server_paths node node_v2 shares shares_download faspex5 faspex5_download faspex5_remote aoc aoc_files server_cmd
include $(DIR_TOP)common.mak
# location of sample code
SRC=src/
EXAMPLES=$(SRC)examples/
UTILS=$(SRC)utils/
# compiled samples
BUILD_DIR=build/
SAMPLES=$(addprefix $(BUILD_DIR),$(TEST_CASES))
# plugins of protoc, with the version of go.mod
GO_TOOLS_DIR=$(BUILD_DIR)tools/
# folder of the gRPC stub code
GO_GRPC_GEN_DIR=$(BUILD_DIR)grpc_aspera/
GO_GRPC_SRCS=$(addprefix $(GO_GRPC_GEN_DIR),transferd.pb.go transferd_grpc.pb.go)
# stub code provided in the SDK
GO_GRPC_SDK_DIR=$(SDK_DIR_EXAMPLES)go/
# comment out this line to use the stub code provided in the SDK, instead of generating it
GO_GRPC_SDK_DIR=
# Run all samples
all:: $(TEST_FLAGS)
# Run one sample
$(DIR_TESTED_FLAG)%: $(BUILD_DIR)% $(FILES_RUNTIME)
	$(SAMPLE_BEGIN)
	$< $(GBL_FILE_SAMPLE)
	$(SAMPLE_END)
build:: $(SAMPLES)
$(SAMPLES): $(BUILD_DIR)%: $(EXAMPLES)%.go $(wildcard $(UTILS)*.go) $(GO_GRPC_SRCS) go.mod
	go build -o $@ $<
test:: $(GO_GRPC_SRCS)
	DIR_TOP=$(DIR_TEST_DATA) go test -count=1 ./$(UTILS)
# each sample is a program: check them one by one
lint:: $(GO_GRPC_SRCS)
	test -z "$$(gofmt -l $(SRC) | tee /dev/stderr)"
	set -e; for code in ./$(UTILS) $(wildcard $(EXAMPLES)*.go); do go vet $$code; go tool staticcheck $$code; done
format::
	gofmt -w $(SRC)
ifeq ($(GO_GRPC_SDK_DIR),)
# generate the stub code: https://grpc.io/docs/languages/go/quickstart/
$(GO_GRPC_SRCS): $(SDK_FILE_PROTO) go.mod
	@echo "Generating stub code from $(SDK_FILE_PROTO)"
	mkdir -p $(GO_GRPC_GEN_DIR) $(GO_TOOLS_DIR)
	go build -o $(GO_TOOLS_DIR) \
	  google.golang.org/protobuf/cmd/protoc-gen-go \
	  google.golang.org/grpc/cmd/protoc-gen-go-grpc
	PATH="$(CURDIR)/$(GO_TOOLS_DIR):$$PATH" protoc \
	  --go_out=$(GO_GRPC_GEN_DIR) \
	  --go_opt=paths=source_relative \
	  --go-grpc_out=$(GO_GRPC_GEN_DIR) \
	  --go-grpc_opt=paths=source_relative \
	  --proto_path=$(dir $(SDK_FILE_PROTO)) \
	  $(SDK_FILE_PROTO)
else
# copy the stub code from the SDK
$(GO_GRPC_SRCS): $(SDK_FILE_PROTO)
	@echo "Copying stub code from $(GO_GRPC_SDK_DIR)"
	mkdir -p $(GO_GRPC_GEN_DIR)
	cp $(addprefix $(GO_GRPC_SDK_DIR),$(notdir $(GO_GRPC_SRCS))) $(GO_GRPC_GEN_DIR)
endif
clean::
	rm -f $(SAMPLES)
clobber::
	rm -fr $(BUILD_DIR)
