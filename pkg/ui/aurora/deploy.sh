#!/usr/bin/env bash
# Only invoked after signing and regular validation. Never stop a running app.
set -euo pipefail
rpm=$1 id=$2 version=$3 arch=$4 target=$5 start=$6
[[ $id =~ ^[a-z][a-z0-9]*\.[a-z][a-z0-9]*\.[a-z][a-z0-9]*$ &&
   $version =~ ^[0-9]+(\.[0-9]+)*-[0-9]+$ && $arch =~ ^(x86_64|aarch64)$ ]]
opts=(-o BatchMode=yes -o ConnectTimeout=8)
if [[ -z $target ]]; then
    target=defaultuser@localhost
    opts+=(-o Port=2223 -i "$HOME/AuroraOS/vmshare/ssh/private_keys/sdk")
else
    [[ $target =~ ^[a-zA-Z0-9][a-zA-Z0-9_.-]*$ ]]
fi
remote() { ssh "${opts[@]}" "$target" "$@"; }
[[ $(remote uname -m) == "$arch" ]] || { echo "Target architecture mismatch" >&2; exit 1; }
current="/opt/app/$id/current"
expected="/opt/app/$id/$version"
if [[ $(remote "readlink $current || true") == "$expected" ]]; then
    echo "Already installed: $id $version. Increment release to replace it."
else
    dir=$(remote 'mktemp -d /tmp/blood-XXXXXXXX')
    [[ $dir =~ ^/tmp/blood-[[:alnum:]]{8}$ ]]
    trap 'remote "rm -f $dir/app.rpm; rmdir $dir" || true' EXIT
    scp "${opts[@]}" "$rpm" "$target:$dir/app.rpm"
    remote "sh -s -- $dir/app.rpm $current $expected" <<'REMOTE'
set -eu
gdbus call --system --dest ru.omp.APM --object-path /ru/omp/APM \
    --method ru.omp.APM.Install "$1" '{}'
for i in $(seq 1 60); do
    [ "$(readlink "$2" || true)" = "$3" ] && exit 0
    sleep 1
done
echo "APM did not activate $3. Check APM logs and close any running instance." >&2
exit 1
REMOTE
    echo "Installed: $id $version"
fi
remote "sh -s -- $id $version" <<'REMOTE'
set -eu
apm() { gdbus call --system --dest ru.omp.APM --object-path /ru/omp/APM --method "ru.omp.APM.$1" "$2"; }
package=$(apm GetPackage "$1")
echo "$package" | grep -Fq "'general.version': '$2'" || { echo "APM registration mismatch" >&2; exit 1; }
[ "$(apm CheckPackageHasPendingUpgrade "$1")" = '(false,)' ] || { echo "Upgrade pending" >&2; exit 1; }
REMOTE
if [[ $start == ON ]]; then
    remote "sh -s -- $id" <<'REMOTE'
set -eu
control() {
    method=$1
    shift
    gdbus call --session --dest ru.omp.RuntimeManager --object-path /ru/omp/RuntimeManager/Control1 \
        --method "ru.omp.RuntimeManager.Control1.$method" "$@"
}
running() { control GetRunningApplications | grep -Fq "('$1', "; }
if ! running "$1"; then control Start "$1"; fi
for i in $(seq 1 10); do
    sleep 1
    if running "$1"; then echo "Running: $1"; exit 0; fi
done
echo "RuntimeManager did not report $1 running" >&2
exit 1
REMOTE
fi
