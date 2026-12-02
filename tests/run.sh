#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
scratch=$(mktemp -d "$PWD/build/tests.XXXXXX")
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
clang -arch arm64 -O2 -std=c11 -Wall -Wextra -Werror -pthread -Isrc tests/writer_test.c src/pkt_writer.c -o "$scratch/writer_test"
clang -arch arm64 -O2 -std=c11 -Wall -Wextra -Werror -pthread -Isrc tests/capture_test.c src/pkt_writer.c src/arm64_hook.c -o "$scratch/capture_test"
"$scratch/writer_test" "$scratch/writer.pkt"
"$scratch/capture_test" "$scratch/capture.pkt"
python3 - "$scratch" <<'PY'
from pathlib import Path
import sys
from inspect_pkt import inspect_capture
root=Path(sys.argv[1])
writer=inspect_capture(root/'writer.pkt',0)
assert writer['build_matches'] and writer['packets']==400
assert writer['directions']=={'CMSG':200,'SMSG':200}
capture=inspect_capture(root/'capture.pkt',10)
assert capture['build_matches'] and capture['packets']==3
assert capture['directions']=={'CMSG':2,'SMSG':1}
assert capture['connections']=={0:1,4294967295:1,1:1}
assert capture['session_key_is_zero']
print('PKT structure, hook buffer checks, direction and connection mapping passed')
PY
