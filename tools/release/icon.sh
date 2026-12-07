#!/bin/sh
set -e
cd "$(dirname "$0")/../.."
OUT=$1
ROM=${2:-${ROM:-disasm}}
if [ "$ROM" = disasm ]; then
	[ -f build/disasm/rev1.sms ] || make -s ROM=disasm build/disasm/rev1.sms
	ROM=build/disasm/rev1.sms
fi
python3 -I tools/release/make_icon.py --rom "$ROM" "$OUT"
