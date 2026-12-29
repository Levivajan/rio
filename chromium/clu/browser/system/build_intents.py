#!/usr/bin/env python3
# Copyright 2026 The Rio Authors. All rights reserved.
"""Builds Rio's App Intents (clu_intents.swift) the way Xcode does, with the SDK's swiftc and the toolchain's
appintentsmetadataprocessor: a static library the browser links, its Objective-C header, and the Metadata.appintents
bundle macOS reads to list the intents in Shortcuts, Siri and the Focus filters."""

import json
import os
import shutil
import subprocess
import sys

TARGET = 'arm64-apple-macos13.0'
MODULE = 'RioIntents'
# The protocols whose conformances the metadata processor reads (Xcode's list).
PROTOCOLS = [
    'AppIntent', 'EntityQuery', 'AppEntity', 'TransientEntity', 'AppEnum', 'AppShortcutProviding',
    'AppShortcutsProvider', 'AnyResolverProviding', 'AppIntentsPackage', 'DynamicOptionsProvider'
]


def run(args, **kwargs):
  return subprocess.check_output(args, text=True, **kwargs).strip()


def main(argv):
  if len(argv) != 7:
    print('usage: build_intents.py <source.swift> <lib.a> <header.h> <metadata dir> <work dir> <swift lib dir>',
          file=sys.stderr)
    return 2
  source, lib, header, metadata, work, swift_libs = [os.path.abspath(a) for a in argv[1:]]
  os.makedirs(work, exist_ok=True)
  sdk = run(['xcrun', '--sdk', 'macosx', '--show-sdk-path'])
  swiftc = run(['xcrun', '--sdk', 'macosx', '--find', 'swiftc'])
  toolchain = os.path.dirname(os.path.dirname(os.path.dirname(swiftc)))
  xcode_build = run(['xcodebuild', '-version']).splitlines()[-1].split()[-1]

  protocols = os.path.join(work, 'protocols.json')
  with open(protocols, 'w') as f:
    json.dump(PROTOCOLS, f)
  const_values = os.path.join(work, MODULE + '.swiftconstvalues')
  subprocess.check_call([
      swiftc, '-parse-as-library', '-emit-library', '-static', '-wmo', '-O', '-swift-version', '5',
      '-module-name', MODULE, '-target', TARGET, '-sdk', sdk, '-emit-objc-header-path', header,
      '-emit-const-values-path', const_values, '-Xfrontend', '-const-gather-protocols-file', '-Xfrontend',
      protocols, '-o', lib, source
  ])

  # The toolchain's back-deployment libraries the Swift objects autolink (libswiftCompatibility*.a), where the
  # browser's link finds them.
  shutil.rmtree(swift_libs, ignore_errors=True)
  os.makedirs(swift_libs)
  toolchain_libs = os.path.join(toolchain, 'usr', 'lib', 'swift', 'macosx')
  for name in os.listdir(toolchain_libs):
    if name.startswith('libswiftCompatibility') and name.endswith('.a'):
      shutil.copy2(os.path.join(toolchain_libs, name), swift_libs)

  sources = os.path.join(work, 'sources.txt')
  with open(sources, 'w') as f:
    f.write(source + '\n')
  const_list = os.path.join(work, 'constvalues.txt')
  with open(const_list, 'w') as f:
    f.write(const_values + '\n')
  out = os.path.join(work, 'metadata')
  shutil.rmtree(out, ignore_errors=True)
  os.makedirs(out)
  subprocess.check_call([
      os.path.join(toolchain, 'usr', 'bin', 'appintentsmetadataprocessor'), '--output', out, '--toolchain-dir',
      toolchain, '--module-name', MODULE, '--sdk-root', sdk, '--xcode-version', xcode_build,
      '--platform-family', 'macOS', '--deployment-target', '13.0', '--target-triple', TARGET,
      '--source-file-list', sources, '--swift-const-vals-list', const_list, '--force'
  ])
  produced = os.path.join(out, 'Metadata.appintents')
  if not os.path.isdir(produced):
    print('build_intents.py: no Metadata.appintents in ' + out, file=sys.stderr)
    return 1
  shutil.rmtree(metadata, ignore_errors=True)
  shutil.copytree(produced, metadata)
  return 0


if __name__ == '__main__':
  sys.exit(main(sys.argv))
