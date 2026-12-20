#!/bin/sh
# Put the manifests in sw/ai64/manifests into a local bare git repository (branch main) that the ti-vision-apps
# bbappend's repo:// URL points at (LC_AI64_MANIFEST_REPO in local.conf). Run it again after changing a manifest.
# Usage: make-manifest-repo.sh REPO_DIR
set -e
repo=$1
[ -n "$repo" ] || { echo "usage: $0 REPO_DIR" >&2; exit 1; }
src=$(cd "$(dirname "$0")/manifests" && pwd)
[ -d "$repo" ] || git init -q --bare -b main "$repo"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git clone -q "$repo" "$tmp/w" 2>/dev/null
cd "$tmp/w"
git checkout -q -B main
cp "$src"/*.xml .
git add -A
if git diff --cached --quiet; then
    echo "$repo: already up to date"
else
    git -c user.name=meta-lc-adapter -c user.email=meta-lc-adapter@localhost commit -q -m "vision apps manifests from sw/ai64/manifests"
    git push -q origin main
    echo "$repo: main is now $(git rev-parse --short HEAD)"
fi
