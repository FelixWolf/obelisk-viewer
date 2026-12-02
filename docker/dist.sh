#!/usr/bin/env bash
# Runs ../dist.sh inside a Debian container (docker/Dockerfile), so a package
# can be made without the host having the toolchains, .NET or vpk.
#
#   docker/dist.sh <linux|windows> <release|debug> [extra cmake configure args]
#
# The same arguments as dist.sh (which checks them). Builds go in build/docker/package-<os>-<config>
# (not build/package-..., the host's), as the host user. Downloaded sources
# are shared with the host's builds (build/_cpm-cache).
#
#   DOCKER=podman docker/dist.sh ...   another container engine
set -euo pipefail

docker=${DOCKER:-docker}

# Which Debian (docker/Dockerfile says why).
case "${1:-}" in
    windows) debian=forky windows=1 ;;
    *) debian=trixie windows=0 ;;
esac
image=obelisk-dist:$debian

root=$(cd "$(dirname "$0")/.." && pwd)

"$docker" build -t "$image" --build-arg DEBIAN="$debian" --build-arg WINDOWS="$windows" \
    -f "$root/docker/Dockerfile" "$root/docker"

tty=()
[[ -t 0 && -t 1 ]] && tty=(-t)

exec "$docker" run --rm -i "${tty[@]}" \
    --user "$(id -u):$(id -g)" \
    -e HOME=/tmp/home \
    -e DOTNET_CLI_HOME=/tmp/home \
    -e VIEWER_BUILD_ROOT=build/docker \
    -v "$root:/src" \
    -w /src \
    "$image" \
    bash -c 'mkdir -p "$HOME" && exec ./dist.sh "$@"' dist.sh "$@"
