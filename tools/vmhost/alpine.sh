# shellcheck shell=sh
# shellcheck disable=SC2154 # $cache: the sourcing script's
# Alpine roots without root (sourced by tools/vmhost/build and
# tools/musl-check, inside a user namespace of theirs): apk.static
# fetched once, packages added into a directory, /dev /proc /sys bound in
# for what runs chrooted there. Needs $cache.

mirror=${ALPINE_MIRROR:-https://dl-cdn.alpinelinux.org/alpine}
branch=edge # river 0.4 and kitty 0.48 are only in edge (2026-09)
repos="-X $mirror/$branch/main -X $mirror/$branch/community"

log() { echo "[vmhost] $*" >&2; }

apk_static() {
  a=$cache/apk.static
  if [ ! -x "$a" ]; then
    log "fetching apk.static"
    mkdir -p "$cache/tmp"
    idx=$cache/tmp/APKINDEX
    curl -sfL "$mirror/$branch/main/x86_64/APKINDEX.tar.gz" | tar -xzO APKINDEX > "$idx"
    v=$(awk '/^P:/{n=substr($0,3)} /^V:/{if(n=="apk-tools-static")print substr($0,3)}' "$idx")
    curl -sfL "$mirror/$branch/main/x86_64/apk-tools-static-$v.apk" |
      tar -xzO sbin/apk.static > "$a"
    chmod +x "$a"
  fi
  echo "$a"
}

# apk into a root directory; the signing keys are skipped (TLS from the
# CDN is what we trust here, it's a throwaway measurement image)
apk_add() {
  root=$1; shift
  mkdir -p "$cache/apk"
  # --initdb is a word or nothing
  # shellcheck disable=SC2046
  "$(apk_static)" --root "$root" --arch x86_64 --allow-untrusted \
    --cache-dir "$cache/apk" $repos --no-progress --quiet \
    $( [ -e "$root/lib/apk/db/installed" ] || echo --initdb ) add "$@" >&2 ||
    true # it counts the owners it can't set here as errors
  # so check what's really there
  "$(apk_static)" --root "$root" info -e "$@" >/dev/null ||
    { log "packages missing in $root"; exit 1; }
}

mount_root() { # /dev, /proc and /sys for what runs chrooted in a root
  for m in dev proc sys; do
    mkdir -p "$1/$m"
    mountpoint -q "$1/$m" || mount --rbind "/$m" "$1/$m"
  done
}

# never leave these mounted: mkfs.ext4 -d and rm -rf would go through.
# Detached whole (-l): in a user namespace the sub-mounts the rbind
# brought along are locked to it, so umount -R stops at the first one
unmount_root() {
  for m in sys proc dev; do
    while mountpoint -q "$1/$m"; do umount -l "$1/$m" || break; done
    if mountpoint -q "$1/$m"; then
      log "$1/$m still mounted, giving up"
      exit 1
    fi
  done
}

in_root() { # run a command chrooted in a root
  root=$1; shift
  mount_root "$root"
  chroot "$root" /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root "$@"
}


# the working tree of repo (new files included, submodules too) into dir,
# over what's there: unchanged files keep their mtimes, so a make there
# only rebuilds what changed
copy_tree() {
  mkdir -p "$2"
  # what goes over, by name (a file git still lists but that is gone here
  # is left out)
  (cd "$1" && {
    git ls-files -z --cached --others --exclude-standard
    git submodule --quiet foreach 'git ls-files -z | sed -z "s|^|$sm_path/|"'
  } | xargs -0 sh -c 'for file; do
      if [ -f "$file" ] || [ -L "$file" ]; then printf "%s\0" "$file"; fi
    done' sh | LC_ALL=C sort -zu) > "$2/.copied.new"
  # the last copy's files that have left the tree since go; what was built
  # there is on no list and stays
  if [ -e "$2/.copied" ]; then
    LC_ALL=C comm -z -23 "$2/.copied" "$2/.copied.new" | (cd "$2" && xargs -0r rm -f --)
  fi
  tar -C "$1" -cf - --no-recursion --null -T "$2/.copied.new" | tar -xpf - -C "$2"
  mv "$2/.copied.new" "$2/.copied"
}
