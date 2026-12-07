#!/bin/sh
set -e
export DEBIAN_FRONTEND=noninteractive
sed -i 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/debian.sources
apt-get -q update >/dev/null
apt-get -q -y install --no-install-recommends dpkg-dev devscripts python3 >/dev/null
mkdir -p /build && cd /build
apt-get -q source chatty >/dev/null
apt-get -q -y build-dep chatty >/dev/null
cd chatty-*/
grep -n "has_mms_feature\|chatty_message_get_text" src/mm/chatty-mm-account.h src/chatty-message.h | head -4
grep -n "^chatty_mmsd_send_mms_async" -A60 src/mm/chatty-mmsd.c | grep -n "text\|files\|attachments" | head -12
python3 /w/patch.py
dch --local +cosmo "Send text longer than one SMS as MMS (LMS)" 2>/dev/null || true
DEB_BUILD_OPTIONS="nocheck nodoc parallel=$(nproc)" dpkg-buildpackage -b -uc -us > /w/out/build.log 2>&1 || { grep -n "error" /w/out/build.log | head -20; tail -15 /w/out/build.log; exit 1; }
cp ../chatty_*.deb /w/out/
ls -la /w/out
