import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import z80tab

if len(sys.argv) != 2:
    sys.exit('usage: gen_interp.py OUT.cpp')
src = z80tab.gen_interp()
os.makedirs(os.path.dirname(os.path.abspath(sys.argv[1])), exist_ok=True)
with open(sys.argv[1], 'w') as f:
    f.write(src)
