#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
set -eu
cd "$(dirname "$0")/../.."
tools/pocket.py test transfer
if [ "$(uname -s)" = Darwin ]; then
    python3 tests/mobile/shortcut.py
fi
