#!/usr/bin/env python3
# Copyright 2026 The Rio Authors. All rights reserved.
"""Builds rio-translate (clu_translator_helper.swift) with the SDK's swiftc: arm64, macOS 26 (Translation without a
view)."""

import subprocess
import sys


def main(argv):
  if len(argv) != 3:
    print('usage: build_translator_helper.py <source.swift> <output>',
          file=sys.stderr)
    return 2
  source, output = argv[1], argv[2]
  return subprocess.call([
      'xcrun', '--sdk', 'macosx', 'swiftc', '-O', '-parse-as-library',
      '-target', 'arm64-apple-macos26.0', '-o', output, source
  ])


if __name__ == '__main__':
  sys.exit(main(sys.argv))
