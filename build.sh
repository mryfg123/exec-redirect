#!/bin/sh
# build.sh - one shot configure/build/test for exec-redirect
#
#   ./build.sh [PREFIX]
#
# PREFIX is the runtime prefix that gets compiled into the library.
# Default: /usr/local

set -eu

prefix=${1:-/usr/local}

cd "$(dirname "$0")"

if [ ! -x ./configure ]; then
	autoreconf -i
fi

./configure --prefix="$prefix"
make
make check

echo
echo "built: $(pwd)/src/.libs/libexec_redirect.so"
echo "prefix compiled in: $prefix"
