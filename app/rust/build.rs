//! Generate the gRPC stub code from transferd.proto.

use std::env;
use std::error::Error;
use std::path::PathBuf;

/// environment variable with the path of the proto file, set by the Makefile, optional
const PROTO_VAR: &str = "SDK_FILE_PROTO";
/// default path of the proto file: in the SDK downloaded with `make sdk`
const PROTO_DEFAULT: &str = concat!(
    env!("CARGO_MANIFEST_DIR"),
    "/../../tmp/transfer_sdk/api/transferd.proto"
);

fn main() -> Result<(), Box<dyn Error>> {
    println!("cargo::rerun-if-env-changed={PROTO_VAR}");
    let proto_file = env::var_os(PROTO_VAR).map_or(PathBuf::from(PROTO_DEFAULT), PathBuf::from);
    let proto_folder = proto_file.parent().ok_or("Invalid path of the proto file")?;
    if !proto_file.is_file() {
        return Err(format!("File not found: {}", proto_file.display()).into());
    }
    // the samples use only the client of the API
    tonic_prost_build::configure()
        .build_server(false)
        .compile_protos(&[proto_file.as_path()], &[proto_folder])?;
    Ok(())
}
