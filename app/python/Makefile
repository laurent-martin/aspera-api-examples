DIR_TOP=$(realpath ../..)/
TEST_CASES=minimal server server_v2 server_download server_resume server_paths node node_v2 node_files shares shares_download faspex5 faspex5_download faspex5_remote aoc aoc_download aoc_files cos cos_node
# not run by `make all`: needs service credentials (parameter `service_credentials` of `cos`)
OTHER_SAMPLES=cos_transfers
include $(DIR_TOP)common.mak
# location of sample code
SRC=src/
EXAMPLES=$(SRC)examples/
# python virtual environment, and its activation script
PYENV_DIR=.venv/
PYENV_ACTIVATE=$(PYENV_DIR)bin/activate
# folder of the gRPC stub code
PY_GRPC_GEN_DIR=$(PYENV_DIR)grpc_aspera/
PY_GRPC_SRCS=$(addprefix $(PY_GRPC_GEN_DIR),transferd_pb2.py transferd_pb2_grpc.py)
# stub code provided in the SDK
PY_GRPC_SDK_DIR=$(SDK_DIR_EXAMPLES)python/
# comment out this line to use the stub code provided in the SDK, instead of generating it
PY_GRPC_SDK_DIR=
# run a command in the virtual environment, with the modules of the samples
PY_RUN=source $(PYENV_ACTIVATE) && PYTHONPATH=$(PY_GRPC_GEN_DIR):$(SRC)
# Run all samples
all:: $(TEST_FLAGS)
# Run one sample
$(DIR_TESTED_FLAG)%: $(EXAMPLES)%.py $(wildcard $(SRC)utils/*.py) $(PY_GRPC_SRCS) $(FILES_RUNTIME)
	$(SAMPLE_BEGIN)
	$(PY_RUN) python $< $(GBL_FILE_SAMPLE)
	$(SAMPLE_END)
build:: $(PY_GRPC_SRCS)
	$(PY_RUN) python -m compileall -q $(SRC)
test:: $(PY_GRPC_SRCS)
	$(PY_RUN) DIR_TOP=$(DIR_TEST_DATA) python -m unittest discover test
lint:: $(PYENV_ACTIVATE)
	$(PY_RUN) ruff check
	$(PY_RUN) ruff format --check
format:: $(PYENV_ACTIVATE)
	$(PY_RUN) ruff format
	$(PY_RUN) ruff check --fix
# install the dependencies
$(PYENV_ACTIVATE): requirements.txt requirements-dev.txt
	python3 -m venv $(PYENV_DIR)
	source $(PYENV_ACTIVATE) && pip install -r requirements.txt -r requirements-dev.txt
	@touch $@
ifeq ($(PY_GRPC_SDK_DIR),)
# generate the stub code: https://grpc.io/docs/languages/python/quickstart/
$(PY_GRPC_SRCS): $(SDK_FILE_PROTO) $(PYENV_ACTIVATE)
	@echo "Generating stub code from $(SDK_FILE_PROTO)"
	mkdir -p $(PY_GRPC_GEN_DIR)
	source $(PYENV_ACTIVATE) && python -m grpc_tools.protoc \
	  --python_out=$(PY_GRPC_GEN_DIR) \
	  --pyi_out=$(PY_GRPC_GEN_DIR) \
	  --grpc_python_out=$(PY_GRPC_GEN_DIR) \
	  --proto_path=$(dir $(SDK_FILE_PROTO)) \
	  $(SDK_FILE_PROTO)
else
# copy the stub code from the SDK
$(PY_GRPC_SRCS): $(SDK_FILE_PROTO) $(PYENV_ACTIVATE)
	@echo "Copying stub code from $(PY_GRPC_SDK_DIR)"
	mkdir -p $(PY_GRPC_GEN_DIR)
	cp $(addprefix $(PY_GRPC_SDK_DIR),$(notdir $(PY_GRPC_SRCS))) $(PY_GRPC_GEN_DIR)
endif
clean::
	find $(SRC) test -name __pycache__ -prune -exec rm -fr {} +
clobber::
	rm -fr $(PYENV_DIR) .ruff_cache
