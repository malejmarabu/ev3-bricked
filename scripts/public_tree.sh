#!/usr/bin/env bash
# Makes copies of this repository and of the kernel that can be public: without the history of the
# system, the Java runtime from Oracle, leftovers of builds, personal files and the names of this computer.
#
# usage: public_tree.sh <folder>
# A new folder gets a new repository. In a folder from the last time the changes are added to its history.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
out="${1:?usage: $0 <folder>}"
cd "$root"
kernel=kernel/linux-7.3.1
project="$(python3 -c 'import json; print(json.load(open("tools/vscode/package.json"))["repository"]["url"].removesuffix(".git"))')"
name="${project##*/}"
if [[ -e "$out" && ! -d "$out/$name/.git" ]]; then echo "$out exists already and is not from this script" >&2; exit 1; fi
mkdir -p "$out"
out="$(cd "$out" && pwd)"

# Compilers write the folder of the source into programs. The same length keeps them working.
export PRIVATE="$HOME"
hide='BEGIN { $p = $ENV{PRIVATE}; ($n = $p) =~ s/[^\/]/x/g } s/\Q$p\E/$n/g'

echo "the kernel"
linux="$out/$name-linux.git"
rm -rf "$linux"   # the same changes get the same hashes again
git clone -q --bare --single-branch --no-tags "$root/$kernel" "$linux"
work="$(mktemp -d)"
( cd "$linux"
  export HIDE="$hide" FILTER_BRANCH_SQUELCH_WARNING=1
  branch="$(git symbolic-ref --short HEAD)"
  git filter-branch -d "$work/filter" \
      --env-filter 'export GIT_COMMITTER_NAME="$GIT_AUTHOR_NAME" GIT_COMMITTER_EMAIL="$GIT_AUTHOR_EMAIL"' \
      --index-filter 'f=firmware/ev3-pru1.fw
          if git rev-parse -q --verify ":$f" >/dev/null; then
              git update-index --cacheinfo "100644,$(git cat-file blob ":$f" | perl -0777 -pe "$HIDE" | git hash-object -w --stdin),$f"
          fi' "$branch" >/dev/null
  git update-ref -d "refs/original/refs/heads/$branch"
  [[ "$branch" == main ]] || git branch -m "$branch" main
  git remote remove origin )
rm -rf "$work"

echo "the system"
tree="$out/$name"
mkdir -p "$tree"
find "$tree" -mindepth 1 -maxdepth 1 ! -name .git -exec rm -rf {} +
skip='^(\.idea/|\.claude/|compile_commands\.json$|rootfs/|rootfs_overlay/home/root/bricked/(ejre|jre$)|kernel/linux-7\.3\.1$|drivers/.*\.mod$)'
{
    git ls-files -z --cached --others --exclude-standard
    # small ones become normal files, only the kernel stays a submodule
    for module in drivers/lego-linux-drivers firmware/pru-firmware firmware/pru-firmware/pru-software-support-package; do
        git -C "$module" ls-files -z | sed -z "s|^|$module/|"
    done
} |
    grep -zvE "$skip" |
    while IFS= read -r -d '' f; do [[ -L "$f" || -f "$f" ]] && printf '%s\0' "$f" || true; done |
    tar --null -T - -cf - | tar -xf - -C "$tree"

cd "$tree"
{ grep -rlaF "$PRIVATE" . || true; } | while IFS= read -r f; do perl -0777 -i -pe "$hide" "$f"; done
[[ -d .git ]] || git init -q -b main
printf '# The kernel is next to this repository.\n[submodule "%s"]\n\tpath = %s\n\turl = ../%s-linux.git\n' $kernel $kernel "$name" > .gitmodules
find . -mindepth 2 -name .gitmodules -delete
mkdir -p $kernel
git add -A -f   # BusyBox ignores files that it needs
git update-index --add --cacheinfo "160000,$(git -C "$linux" rev-parse main),$kernel"

echo "checking"
bad=0
problem() { echo "PROBLEM: $1" >&2; bad=1; }
if find . -name rt.jar -o -name libjvm.so | grep -q .; then problem "a Java runtime is in the copy"; fi
if f="$(grep -rlaE "$PRIVATE|[Cc]:.Users.[A-Z]|$(hostname)" --exclude-dir=.git --exclude-dir=busybox .)"; then problem "personal paths in: $f"; fi
if f="$(grep -rlaE --exclude-dir=.git -e '-----BEGIN [A-Z ]*PRIVATE KEY|ghp_[A-Za-z0-9]{30}|github_pat_[A-Za-z0-9]' .)"; then problem "a key in: $f"; fi
if f="$(git ls-files | grep -E '\.(o|ko|mod|log|jks|p12|key|pem|img|ev3update|apk)$|(^|/)(local\.properties|\.env|id_rsa|id_ed25519)$')"; then problem "files that do not belong there: $f"; fi
if git -C "$linux" log main --format='%ae%n%ce%n%B' | grep -E "$(hostname)|localdomain|$PRIVATE"; then problem "personal data in the history of the kernel"; fi
if [[ -n "$(git status --short --ignored | grep -vE "^[AMDR]  " || true)" ]]; then problem "files that git leaves out"; fi
if git -C "$linux" grep -qF "$PRIVATE" main; then problem "personal paths in the kernel"; fi
[[ $bad == 0 ]] || exit 1

if git rev-parse -q --verify HEAD >/dev/null; then
    cat <<TEXT
$(git diff --cached --name-only | wc -l) files have changed in $tree

  git -C "$linux" push $project-linux.git main
  cd "$tree" && git commit && git push
TEXT
    exit 0
fi
cat <<TEXT
$(git ls-files | wc -l) files are ready in $tree

Create the empty public projects $project and $project-linux on GitHub, then run:
  git -C "$linux" push $project-linux.git main
  cd "$tree" && git commit -m "Bricked OS $(cat VERSION)" && git remote add origin $project.git && git push -u origin main
TEXT
