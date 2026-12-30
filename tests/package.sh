#!/bin/bash
# Checks an unpacked KerfCAM package: package.sh PROGRAM_FOLDER SHARE_FOLDER
# Imports a small drawing and runs every post that ships with it. Leaves package-test.job behind.
set -euo pipefail
cli="$1/kerfcam-cli"
cat > package-test.svg <<'SVG'
<svg xmlns="http://www.w3.org/2000/svg" width="100mm" height="60mm" viewBox="0 0 100 60">
<rect width="100" height="60"/><circle cx="30" cy="30" r="8"/><circle cx="70" cy="30" r="8"/></svg>
SVG
"$cli" import package-test.svg package-test.job
"$cli" info package-test.job
count=0
for post in "$2"/posts/*.scpost; do
  "$cli" post package-test.job "$post" -o package-test.tap
  grep -q "G0*1 X" package-test.tap || { echo "$post wrote no cuts"; exit 1; }
  if grep -qiE "nan|[^a-z]inf" package-test.tap; then echo "$post wrote a bad number"; exit 1; fi
  count=$((count + 1))
done
test "$count" -ge 2
echo "$count posts wrote code"
