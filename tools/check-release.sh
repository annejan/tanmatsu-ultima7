#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# Is this a release build? tools/check-release.sh <application.bin>
# Fails when the test script, the debug log or a path of the build machine is in
# it, or when it has no room in the badge's app partition limit.
set -euo pipefail
bin=$1
bad=0
for text in "test/script.txt" "One exception:" "long tick" "ultima7-profile.bin" "/home/"; do
    if grep -qaF -- "$text" "$bin"; then
        echo "In $bin: $text" >&2
        bad=1
    fi
done
size=$(stat -c %s "$bin")
if [ "$size" -gt 3276800 ]; then
    echo "$bin: $size bytes, more than 3276800" >&2
    bad=1
fi
[ "$bad" = 0 ] && echo "$bin: a release build, $size bytes"
exit "$bad"
