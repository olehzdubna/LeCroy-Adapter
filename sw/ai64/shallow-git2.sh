#!/bin/sh
# Put a shallow bare clone of a git repository into a Yocto DL_DIR, where bitbake's git fetcher looks for its clone
# (git2/<host>.<path with / as .>). bitbake (2.8, scarthgap) always makes full clones, and git.ti.com refused those
# (HTTP 501 on the pack transfer) while shallow ones worked. When the clone holds the recipe's SRCREV on its branch,
# bitbake fetches nothing and unpacks from it.
#
#   shallow-git2.sh DL_DIR URL BRANCH REV [REV...]
#   shallow-git2.sh /path/to/downloads https://git.ti.com/git/edgeai/edgeai-apps-utils.git main 3a80d123... 5a5a694a...
#
# The depth doubles from 16 until all REVs are in the clone. An existing clone that already holds them is kept.
set -e
[ $# -ge 4 ] || { sed -n '2,10p' "$0"; exit 2; }
dl=$1 url=$2 branch=$3
shift 3
name=$(printf '%s' "$url" | sed -E 's#^[a-z]+://##; s#/#.#g')
dir=$dl/git2/$name

has_all() {
	repo=$1
	shift
	for rev in "$@"; do
		git -C "$repo" branch --contains "$rev" --list "$branch" 2>/dev/null | grep -q . || return 1
	done
}

if [ -d "$dir" ] && has_all "$dir" "$@"; then
	echo "$name: already holds $*"
	exit 0
fi
depth=16
while [ $depth -le 4096 ]; do
	rm -rf "$dir.tmp"
	git clone -q --bare --depth $depth --branch "$branch" "$url" "$dir.tmp"
	if has_all "$dir.tmp" "$@"; then
		rm -rf "$dir" "$dl/git2/$name.done"
		mv "$dir.tmp" "$dir"
		echo "$name: depth $depth holds $*"
		exit 0
	fi
	depth=$((depth * 2))
done
rm -rf "$dir.tmp"
echo "$name: $* not found within depth 4096 of $branch" >&2
exit 1
