#!/bin/bash
# Builds a signed apt repository from one .deb (for GitHub Pages).
# Usage: GPG_PRIVATE_KEY="$(cat key.asc)" packaging/make-apt-repo.sh <file.deb> <output-dir>
# Layout: pool/main/*.deb, dists/stable/{Release,InRelease,Release.gpg}, key.gpg (armored public key), index.html
set -euo pipefail
DEB=${1:?usage: make-apt-repo.sh <file.deb> <output-dir>}
OUT=${2:?missing output dir}
: "${GPG_PRIVATE_KEY:?set GPG_PRIVATE_KEY to the armored private signing key}"
SITE=${SITE_URL:-https://esrafilian-amir.github.io/SystemStatus}

export GNUPGHOME; GNUPGHOME=$(mktemp -d); chmod 700 "$GNUPGHOME"
trap 'gpgconf --kill gpg-agent >/dev/null 2>&1 || true; rm -rf "$GNUPGHOME"' EXIT
printf '%s\n' "$GPG_PRIVATE_KEY" | gpg --batch --quiet --import
FPR=$(gpg --batch --list-secret-keys --with-colons | awk -F: '/^fpr:/{print $10; exit}')
[ -n "$FPR" ] || { echo "no secret key found in GPG_PRIVATE_KEY" >&2; exit 1; }
SIGN=(gpg --batch --yes --pinentry-mode loopback --passphrase "${GPG_PASSPHRASE:-}" --local-user "$FPR")

rm -rf "$OUT"; mkdir -p "$OUT/pool/main" "$OUT/dists/stable/main/binary-amd64"
cp "$DEB" "$OUT/pool/main/"
cd "$OUT"
apt-ftparchive packages pool/main > dists/stable/main/binary-amd64/Packages
gzip -9 -k dists/stable/main/binary-amd64/Packages
apt-ftparchive \
  -o APT::FTPArchive::Release::Origin=SystemStatus \
  -o APT::FTPArchive::Release::Label=SystemStatus \
  -o APT::FTPArchive::Release::Suite=stable \
  -o APT::FTPArchive::Release::Codename=stable \
  -o APT::FTPArchive::Release::Architectures=amd64 \
  -o APT::FTPArchive::Release::Components=main \
  release dists/stable > dists/stable/Release.tmp
mv dists/stable/Release.tmp dists/stable/Release
"${SIGN[@]}" --clearsign -o dists/stable/InRelease dists/stable/Release
"${SIGN[@]}" --armor --detach-sign -o dists/stable/Release.gpg dists/stable/Release
gpg --batch --armor --export "$FPR" > key.gpg      # armored: 'gpg --dearmor' turns it into a keyring
touch .nojekyll

cat > index.html <<HTML
<!doctype html><meta charset="utf-8"><title>System Status apt repository</title>
<body style="font-family:sans-serif;max-width:48em;margin:2em auto;line-height:1.5">
<h1>System Status apt repository</h1>
<p>Add the repository once, then install and update with apt:</p>
<pre>curl -fsSL $SITE/key.gpg | sudo gpg --dearmor -o /etc/apt/keyrings/systemstatus.gpg
echo "deb [signed-by=/etc/apt/keyrings/systemstatus.gpg] $SITE stable main" | sudo tee /etc/apt/sources.list.d/systemstatus.list
sudo apt update &amp;&amp; sudo apt install systemstatus</pre>
<p>Source and releases: <a href="https://github.com/esrafilian-amir/SystemStatus">github.com/esrafilian-amir/SystemStatus</a></p>
HTML
echo "Repository written to $OUT (signed by $FPR)"
