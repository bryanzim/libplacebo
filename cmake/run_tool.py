#!/usr/bin/env python3
# Runs one of the code generators with the bundled Python modules on sys.path.
#
#   run_tool.py <script.py | -m module> [args...]

import os
import runpy
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
THIRDPARTY = os.path.join(ROOT, '3rdparty')

sys.path[0:0] = [
    os.path.join(THIRDPARTY, 'jinja', 'src'),
    os.path.join(THIRDPARTY, 'markupsafe', 'src'),
    os.path.join(THIRDPARTY, 'glad'),
]


def main():
    args = sys.argv[1:]
    if args[0] == '-m':
        sys.argv = args[1:]
        runpy.run_module(args[1], run_name='__main__', alter_sys=True)
    else:
        sys.argv = args
        sys.path.insert(0, os.path.dirname(os.path.abspath(args[0])))
        runpy.run_path(args[0], run_name='__main__')


if __name__ == '__main__':
    main()
