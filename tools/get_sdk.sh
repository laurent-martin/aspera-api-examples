#!/bin/bash
# Download the Aspera Transfer Daemon SDK, and extract it to the folder `sdk_dir` of config/paths.yaml
# Usage: tools/get_sdk.sh [<PLATFORM>]
# By default, the platform is the one of this computer. On Windows, execute this script in Git Bash.
set -eo pipefail
SDK_LOCATION_URL=https://ibm.biz/sdk_location
# target of the redirection of the first URL, used if it does not answer
SDK_LOCATION_FALLBACK_URL=https://raw.githubusercontent.com/IBM/aspera-cli/refs/heads/main/docs/sdk_location.yaml
DIR_TOP=$(cd "$(dirname "$0")/.." && pwd)
# get a path from config/paths.yaml
project_path() {
	echo "$DIR_TOP/$(sed -n -e "s/^$1: //p" "$DIR_TOP/config/paths.yaml")"
}
# get the platform of this computer, as in the list of SDKs: <os>-<cpu>
detect_platform() {
	local os cpu
	cpu=$(uname -m)
	case $(uname -s) in
		Darwin) os=osx;;
		Linux) os=linux;;
		AIX) os=aix; cpu=ppc64;;
		MINGW*|MSYS*|CYGWIN*) os=windows; cpu=x86_64;;
		*) os=$(uname -s);;
	esac
	case $cpu in
		aarch64) cpu=arm64;;
		s390x) cpu=s390;;
	esac
	echo "$os-$cpu"
}
TMP_DIR=$(project_path temp)
SDK_DIR=$(project_path sdk_dir)
DAEMON=$(project_path sdk_daemon)
PLATFORM=${1:-$(detect_platform)}
if test -e "$DAEMON" || test -e "$DAEMON.exe"; then
	echo "The SDK is already in $SDK_DIR: to download it again, delete this folder first"
	exit 0
fi
if test -e "$SDK_DIR"; then
	echo "The SDK in $SDK_DIR is not complete: delete this folder, and try again"
	exit 1
fi
if ! SDK_LIST=$(curl -fsSL --connect-timeout 10 --max-time 30 $SDK_LOCATION_URL); then
	echo "No answer from $SDK_LOCATION_URL, trying $SDK_LOCATION_FALLBACK_URL"
	if ! SDK_LIST=$(curl -fsSL --retry 5 --connect-timeout 20 $SDK_LOCATION_FALLBACK_URL); then
		echo "Failed to download the list of SDKs: $SDK_LOCATION_FALLBACK_URL"
		exit 1
	fi
fi
# latest version for the platform: YAML list of entries with keys version, platform, url (in any order)
SDK_URL=$(awk -v platform="$PLATFORM" '
  function flush() { if (pf == platform && url != "") print version, url; version = ""; url = ""; pf = "" }
  /^- / {flush(); sub(/^- /, "  ")}
  $1 == "version:" {version = $2}
  $1 == "platform:" {pf = $2}
  $1 == "url:" {url = $2}
  END {flush()}
' <<< "$SDK_LIST" | sort -V | tail -n1 | cut -d' ' -f2)
if test -z "$SDK_URL"; then
	echo "No SDK found for platform: $PLATFORM, see $SDK_LOCATION_URL"
	exit 1
fi
echo "Downloading the Transfer Daemon SDK for $PLATFORM from $SDK_URL"
# work in a new folder: the SDK is moved to its folder only when it is complete
mkdir -p "$TMP_DIR"
WORK_DIR=$(mktemp -d "$TMP_DIR/download.XXXXXX")
SDK_ARCHIVE=$WORK_DIR/${SDK_URL##*/}
curl -fsSL --retry 5 --connect-timeout 20 -o "$SDK_ARCHIVE" "$SDK_URL"
mkdir "$WORK_DIR/sdk"
case $SDK_ARCHIVE in
	*.zip)
		if command -v unzip > /dev/null; then
			unzip -q "$SDK_ARCHIVE" -d "$WORK_DIR/sdk"
		else
			# Git Bash may not have unzip: the tar of Windows reads zip archives, the one of Git Bash does not
			(cd "$WORK_DIR" && "$(cygpath "$SYSTEMROOT")/System32/tar.exe" -xf "${SDK_ARCHIVE##*/}" -C sdk)
		fi
		;;
	*.tar.gz) tar -xzf "$SDK_ARCHIVE" -C "$WORK_DIR/sdk";;
	*) echo "Unknown archive format: $SDK_ARCHIVE"; exit 1;;
esac
# the archive has a single main folder
main_folder=$WORK_DIR/sdk/$(ls "$WORK_DIR/sdk")
if ! version=$("$main_folder/${DAEMON#"$SDK_DIR"/}" version); then
	echo "The SDK for $PLATFORM does not run on this computer: check the platform"
	exit 1
fi
# optional: create metadata file
echo "$version" | sed -Ee 's|^(.*) version (.*\..*)|<product><name>\1</name><version>\2</version></product>|' > "$main_folder/product-info.mf"
mv "$main_folder" "$SDK_DIR"
rm "$SDK_ARCHIVE"
rmdir "$WORK_DIR/sdk" "$WORK_DIR"
echo "The SDK is in $SDK_DIR"
