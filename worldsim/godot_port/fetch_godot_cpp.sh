#!/usr/bin/env bash
# Fetch godot-cpp (the C++ bindings) into gdextension/godot-cpp.
# Pick the branch matching your Godot editor version (4.2 / 4.3 / 4.4 ...).
#
# Tries `git clone` first; if git egress to GitHub is restricted but plain HTTPS
# works (some CI/sandboxes scope git but allow HTTPS), falls back to a source
# tarball via curl — enough to build, since godot-cpp 4.x bundles the gdextension
# headers + extension_api.json (no submodules needed).
set -e
BRANCH="${1:-4.3}"
cd "$(dirname "$0")/gdextension"

if [ -d godot-cpp ]; then
  echo "godot-cpp already present."
  exit 0
fi

if git clone -b "$BRANCH" --depth 1 https://github.com/godotengine/godot-cpp.git 2>/dev/null; then
  echo "done (git). Now build:  cd gdextension && scons platform=<linux|windows|macos> target=template_release"
  exit 0
fi

echo "git clone failed (restricted git egress?) — falling back to HTTPS tarball ..."
curl -sSL --fail -o /tmp/godot-cpp.tar.gz \
  "https://codeload.github.com/godotengine/godot-cpp/tar.gz/refs/heads/$BRANCH"
tar xzf /tmp/godot-cpp.tar.gz -C /tmp
mv "/tmp/godot-cpp-$BRANCH" godot-cpp
rm -f /tmp/godot-cpp.tar.gz
echo "done (tarball). Now build:  cd gdextension && scons platform=<linux|windows|macos> target=template_release"
