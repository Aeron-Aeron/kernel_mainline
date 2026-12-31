#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
pmbootstrap=${1:-pmbootstrap}
aports=$($pmbootstrap config aports)
target="$aports/device/testing"

for package in \
	linux-xiaomi-ruby \
	firmware-xiaomi-ruby \
	device-xiaomi-ruby
do
	mkdir -p "$target/$package"
	cp -a "$script_dir/$package/." "$target/$package/"
done

echo "Ruby packages synchronized to $target"
