#!/bin/bash
# usage: hist.sh <gitdir-root> <outdir> <org> <repo> <branch>...   (full-history, blob-less) -> list every historical blob sha of vulkan*.so
root="$1"; out="$2"; org="$3"; repo="$4"; shift 4
d="$root/$org--$repo"; mkdir -p "$out"
for b in "$@"; do
  f="$out/$org--$repo--$(echo $b | tr / _).hist"
  [ -s "$f" ] && continue
  if timeout 900 git -C "$d" fetch -q --filter=blob:none --unshallow origin "$b" 2>/dev/null || timeout 900 git -C "$d" fetch -q --filter=blob:none origin "$b" 2>"$f.err"; then
    git -C "$d" -c core.quotepath=off log --format='C %H %cs %s' --raw --no-abbrev --no-renames FETCH_HEAD -- '*vulkan.*.so' 2>/dev/null | awk '/^C /{c=$2; dt=$3; next} /^:/{print $4, $6, c, dt}' | grep 'lib64' > "$f"
    echo "$org/$repo $b: $(wc -l < "$f") historical vulkan lib64 blob entries, $(awk '{print $1}' "$f" | sort -u | wc -l) unique"
  else echo "$org/$repo $b: FAILED $(tail -1 "$f.err" 2>/dev/null)"; fi
done
