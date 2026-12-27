DIR_TOP=$(realpath ../..)/
TEST_CASES=minimal server server_v2 server_download server_resume server_paths node node_v2 shares shares_download faspex5 faspex5_download faspex5_remote aoc aoc_files server_cmd
include $(DIR_TOP)common.mak
# location of sample code
SRC=src/
EXAMPLES=$(SRC)examples/
# files of the project: dependencies and generation of the stub code
RUST_PROJECT=Cargo.toml Cargo.lock build.rs
# used in build.rs, to generate the gRPC stub code
export SDK_FILE_PROTO
# Run all samples
all:: $(TEST_FLAGS)
# Run one sample
$(DIR_TESTED_FLAG)%: $(EXAMPLES)%.rs $(SRC)lib.rs $(wildcard $(SRC)utils/*.rs) $(RUST_PROJECT) $(FILES_RUNTIME)
	$(SAMPLE_BEGIN)
	cargo run --quiet --locked --bin $(notdir $@) $(GBL_FILE_SAMPLE)
	$(SAMPLE_END)
build:: $(SDK_FILE_PROTO)
	cargo build --locked
test:: $(SDK_FILE_PROTO)
	DIR_TOP=$(DIR_TEST_DATA) cargo test --locked --test test_utils
lint:: $(SDK_FILE_PROTO)
	cargo clippy --all-targets --locked -- -D warnings
	cargo fmt --check
format::
	cargo fmt
clean::
	cargo clean --quiet --package samples
clobber::
	rm -fr target
