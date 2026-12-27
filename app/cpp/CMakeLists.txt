# Build samples
# @param sdk_cpp_dir: Path to the gRPC stub code provided in the SDK, or empty to generate it
# @param aspera_proto_file: Path to the Aspera Proto file
# @param samples: List of samples

# cspell:ignore protoc absl libprotobuf protobuf
cmake_minimum_required(VERSION 3.28)

project(AsperaSamples LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Boost CONFIG REQUIRED)
message(STATUS "Using Boost ${Boost_VERSION}")
find_package(yaml-cpp CONFIG REQUIRED)
message(STATUS "Using yaml-cpp ${yaml-cpp_VERSION}")
# Homebrew provides a CMake package configuration for protobuf, Debian and Ubuntu do not.
# Without it, use the module FindProtobuf of CMake.
find_package(Protobuf CONFIG QUIET)
if(NOT Protobuf_FOUND)
  find_package(Protobuf MODULE REQUIRED)
endif()
message(STATUS "Using protobuf ${Protobuf_VERSION}")
find_package(gRPC CONFIG REQUIRED)
message(STATUS "Using gRPC ${gRPC_VERSION}")
# OpenSSL of the system, the same as gRPC: a program must not have two versions of it
find_package(OpenSSL 3 REQUIRED)
message(STATUS "Using OpenSSL ${OPENSSL_VERSION}")

# Create the source directory where files will be gen_out
set(gen_src_dir "${CMAKE_CURRENT_BINARY_DIR}/grpc_gen_src")
file(MAKE_DIRECTORY "${gen_src_dir}")

include(BuildGrpc.cmake)

# if variable sdk_cpp_dir is set, use the sources provided in the SDK source directory
# otherwise, generate the sources
if(sdk_cpp_dir)
  message(STATUS "Using sources provided in ${sdk_cpp_dir}")
  get_grpc_file_lists(sdk "${aspera_proto_file}" "${sdk_cpp_dir}")
  # Copy the sources from the SDK source directory
  foreach(_file ${sdk_files})
    message(STATUS "Copying ${_file} to ${gen_src_dir}")
    file(COPY ${_file} DESTINATION ${gen_src_dir})
  endforeach()
  get_grpc_file_lists(gen_out "${aspera_proto_file}" "${gen_src_dir}")
else()
  message(STATUS "Generating sources for ${aspera_proto_file}")
  target_grpc_library(gen_out "${aspera_proto_file}" ${gen_src_dir})
endif()

# Library with the gRPC stub code
add_library(aspera_client ${gen_out_sources})
# *.pb.h files generated from proto file: SYSTEM hides the warnings of code that is not ours
target_include_directories(aspera_client SYSTEM PUBLIC "${gen_src_dir}")
target_link_libraries(aspera_client PUBLIC protobuf::libprotobuf gRPC::grpc++)

# Helper classes: compiled once, for all samples
add_library(utils
  src/utils/configuration.cpp
  src/utils/rest.cpp
  src/utils/transfer_client.cpp
)
target_include_directories(utils PUBLIC src)
target_compile_options(utils PUBLIC $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra>)
# the libraries of Conan are first: the folder of the system libraries (gRPC) may have another version of Boost
target_link_libraries(utils PUBLIC
  Boost::headers
  Boost::filesystem
  Boost::json
  Boost::log
  Boost::log_setup
  Boost::process
  Boost::regex
  Boost::url
  yaml-cpp::yaml-cpp
  aspera_client
  OpenSSL::SSL
  OpenSSL::Crypto
)

foreach(_sample ${samples})
  add_executable(${_sample} "src/examples/${_sample}.cpp")
  target_link_libraries(${_sample} PRIVATE utils)
endforeach()

# Unit tests of the helper classes
add_executable(test_utils test/test_utils.cpp)
target_link_libraries(test_utils PRIVATE utils)
