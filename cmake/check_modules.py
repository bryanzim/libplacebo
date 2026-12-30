#!/usr/bin/env python3
import importlib.util
import sys

sys.exit(0 if all(importlib.util.find_spec(m) for m in sys.argv[1:]) else 1)
