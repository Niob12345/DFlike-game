#!/usr/bin/env bash
# Fetch godot-cpp (the C++ bindings) into gdextension/godot-cpp.
# Pick the branch matching your Godot editor version (4.2 / 4.3 / 4.4 ...).
set -e
BRANCH="${1:-4.3}"
cd "$(dirname "$0")/gdextension"
if [ -d godot-cpp ]; then
  echo "godot-cpp already present — pulling latest on $BRANCH"
  git -C godot-cpp fetch origin "$BRANCH" && git -C godot-cpp checkout "$BRANCH" && git -C godot-cpp pull
else
  echo "cloning godot-cpp branch $BRANCH ..."
  git clone -b "$BRANCH" https://github.com/godotengine/godot-cpp.git
fi
echo "done. Now build:  cd gdextension && scons platform=<linux|windows|macos> target=template_release"
