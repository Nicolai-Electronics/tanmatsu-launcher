#!/usr/bin/env bash
# Publish launcher.bin from each downloaded build artifact to the OTA server.
#
# Usage: deploy-ota.sh <channel> <artifacts-dir>
#
#   <channel>        "experimental" or "staging" (anything else is refused)
#   <artifacts-dir>  directory containing one sub-directory per device, as
#                    created by actions/download-artifact, each holding a
#                    launcher.bin
#
# Every <artifacts-dir>/<device>/launcher.bin is uploaded as
# $WEBROOT/<device>-<channel>.bin. The upload goes to a temporary file first
# and is moved into place, so clients never see a partially written image.
#
# This script never writes, moves or deletes <device>-stable.bin: the channel
# is restricted to an allow-list and the final target name is checked again
# before each upload.
#
# Required environment:
#   HOST, SSH_PORT, SSH_USER, WEBROOT
#   SSH_PRIVATE_KEY   private key used to log in
# Optional environment:
#   SSH_KNOWN_HOSTS   known_hosts line(s) for the server; if empty, the host
#                     key is fetched with ssh-keyscan

set -euo pipefail

if [[ $# -ne 2 ]]; then
    echo "Usage: $0 <experimental|staging> <artifacts-dir>" >&2
    exit 2
fi

channel="$1"
src="$2"

case "$channel" in
    experimental|staging) ;;
    *)
        echo "Refusing to deploy to channel '$channel': only 'experimental' and 'staging' are allowed" >&2
        exit 1
        ;;
esac

: "${HOST:?HOST is not set}"
: "${SSH_PORT:?SSH_PORT is not set}"
: "${SSH_USER:?SSH_USER is not set}"
: "${WEBROOT:?WEBROOT is not set}"
: "${SSH_PRIVATE_KEY:?SSH_PRIVATE_KEY is not set}"

if [[ "$WEBROOT" == *"'"* ]]; then
    echo "WEBROOT must not contain single quotes" >&2
    exit 1
fi

if [[ ! -d "$src" ]]; then
    echo "Artifacts directory '$src' does not exist" >&2
    exit 1
fi

# --- SSH setup --------------------------------------------------------------

ssh_dir="$(mktemp -d)"
trap 'rm -rf "$ssh_dir"' EXIT
key_file="$ssh_dir/id_deploy"
known_hosts="$ssh_dir/known_hosts"

printf '%s\n' "$SSH_PRIVATE_KEY" > "$key_file"
chmod 600 "$key_file"

if [[ -n "${SSH_KNOWN_HOSTS:-}" ]]; then
    printf '%s\n' "$SSH_KNOWN_HOSTS" > "$known_hosts"
else
    echo "SSH_KNOWN_HOSTS not set, fetching host key with ssh-keyscan"
    ssh-keyscan -p "$SSH_PORT" -H "$HOST" > "$known_hosts" 2>/dev/null
fi

if [[ ! -s "$known_hosts" ]]; then
    echo "No host key available for $HOST:$SSH_PORT" >&2
    exit 1
fi

ssh_cmd=(
    ssh
    -p "$SSH_PORT"
    -i "$key_file"
    -o IdentitiesOnly=yes
    -o BatchMode=yes
    -o StrictHostKeyChecking=yes
    -o UserKnownHostsFile="$known_hosts"
    -o ConnectTimeout=30
    "$SSH_USER@$HOST"
)

# --- Upload -----------------------------------------------------------------

count=0
shopt -s nullglob
for dir in "$src"/*/; do
    device="$(basename "$dir")"
    bin="${dir%/}/launcher.bin"

    if [[ ! "$device" =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]]; then
        echo "Refusing unexpected device name '$device'" >&2
        exit 1
    fi

    if [[ ! -f "$bin" ]]; then
        echo "Skipping $device: no launcher.bin in artifact"
        continue
    fi

    target="${device}-${channel}.bin"

    # Hard guard: never touch the stable images.
    if [[ "$target" == *-stable.bin || "$target" != *-"$channel".bin ]]; then
        echo "Refusing to write '$target'" >&2
        exit 1
    fi

    echo "Uploading $bin -> $WEBROOT/$target ($(stat -c %s "$bin") bytes)"

    # Write to a fresh mktemp file (never follows an existing symlink), make it
    # world-readable for the web server, then atomically rename it into place.
    "${ssh_cmd[@]}" "set -e
cd -- '$WEBROOT'
tmp=\$(mktemp '.$target.XXXXXX')
trap 'rm -f \"\$tmp\"' EXIT
cat > \"\$tmp\"
chmod 644 \"\$tmp\"
mv -f \"\$tmp\" '$target'" < "$bin"

    count=$((count + 1))
done

if [[ $count -eq 0 ]]; then
    echo "No launcher.bin files found in '$src'" >&2
    exit 1
fi

echo "Published $count image(s) to the $channel channel"
