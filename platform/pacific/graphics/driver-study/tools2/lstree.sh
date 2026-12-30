#!/bin/bash
# usage: lstree.sh <gitdir-root> <outdir> <org> <repo> [branch-regex]
# treeless, checkout-less fetch of each matching branch; writes "<blobsha> <path>" listings for Adreno driver files.
root="$1"; out="$2"; org="$3"; repo="$4"; rx="${5:-lineage-(17|18|19|20|21|22|23)}"
d="$root/$org--$repo"; mkdir -p "$d" "$out"
if [ ! -d "$d/.git" ] && [ ! -f "$d/HEAD" ]; then git init -q --bare "$d"; git -C "$d" remote add origin "${BASEURL:-https://github.com}/${org#gl-}/$repo${BASEURL:+.git}"; fi
brs=$(timeout 90 git -C "$d" ls-remote --heads origin 2>/dev/null | sed 's#.*refs/heads/##' | grep -E "$rx")
if [ -z "$brs" ]; then echo "$org/$repo: no matching branches (or unreachable)"; exit 0; fi
for b in $brs; do
  f="$out/$org--$repo--$(echo $b | tr / _).txt"
  [ -s "$f" ] && continue
  if timeout 600 git -C "$d" fetch -q --depth 1 --filter=blob:none origin "$b" 2>"$f.err"; then
    c=$(git -C "$d" rev-parse FETCH_HEAD)
    git -C "$d" ls-tree -r FETCH_HEAD | awk -v c=$c '{print $3, $4, c}' | grep -E '(vulkan\.[A-Za-z0-9_]+\.so|libGLESv2_adreno\.so|libgsl\.so|libllvm-glnext\.so|libadreno_utils\.so|libEGL_adreno\.so|libq3dtools_adreno\.so|libGLESv1_CM_adreno\.so|libllvm-qgl\.so|a5[0-9][0-9]_[a-z0-9]+\.fw|a530_zap)' > "$f"
    echo "$org/$repo $b $c: $(wc -l < "$f") files, $(grep -c vulkan "$f") vulkan"
    rm -f "$f.err"
  else echo "$org/$repo $b: FETCH FAILED $(tail -1 "$f.err")"; fi
done
