# zip-test-full.sh: checks zip-test.sh and zip-test-poco.sh share for what the zips do since 2026-12-07 (sourced,
# bash). The caller defines ok and bad (one line each, bad counting), SUDO ("sudo -n", or nothing as root), F (its
# work folder), and for the installed root: rcat PATH (its content), rmode PATH (its mode in octal: 755, 1777;
# nothing when PATH is not there), rtype PATH (regular, directory, symlink ...; nothing) and rinfo DIR (the root's
# /var/lib/dpkg/info into DIR/info). Over debugfs in the harnesses; over a mounted tree in a dry run.

# memcheck LABEL ZIP TMP: how the system's parts went (install.sh chunks and write N, zips from 2026-12-07 on):
# recovery's own unzip streams each part from the package to its place, O_DIRECT where that is a partition (and
# recovery's dd has the flag: toybox 0.8.12 on; LineageOS 22.2's 0.8.11, the POCO's, says "bad iflag=direct", and
# there it is written cached), and each is read back from the storage right after it is written. The memory log (TMP/vibeos-mem.log, what pmsg sends to
# /dev/pmsg0 too) names the write path and every part read back right, and stops as often as it starts (no sampler
# left); nothing of half a part's size is left in recovery's /tmp (TMP): no part went through it. A zip from before
# (no streaming in its install.sh): nothing checked
memcheck() {
	local L=$3/vibeos-mem.log n cb w k kind big dw="(written O_DIRECT)"
	unzip -p "$2" install.sh 2> /dev/null | grep -qF 'unzip -p "$ZIP" rootfs.img.' || return 0
	# recovery's own dd (TMP is its /tmp): a toybox without the flag stops at parsing it
	$SUDO chroot "${3%/tmp}" /system/bin/dd if=/dev/null of=/dev/null count=0 iflag=direct 2>&1 | grep -q 'bad iflag' &&
		dw="(written cached: this recovery's dd has no O_DIRECT)"
	read -r n cb <<< "$(unzip -p "$2" vibeos-sums.txt 2> /dev/null | awk '$1 == "chunks" { print $2, $3 }')"
	[ -n "$n" ] && [ -n "$cb" ] || { bad "$1: no chunks line in the zip's sums"; return; }
	$SUDO cat $L > $F/$1.mem.log 2> /dev/null || { bad "$1: no memory log ($L)"; return; }
	kind=$($SUDO grep '^kind=' $3/vibeos.prop 2> /dev/null | tail -n 1 | cut -d= -f2)
	w=$(grep -m 1 ' write path: ' $F/$1.mem.log | sed 's/^vibeos [0-9:]* write path: //')
	case "$kind:$w" in
	part:"$n parts unzipped from /sideload/"*" $dw"|nested:"$n parts unzipped from /sideload/"*" $dw"|image:"$n parts unzipped from /sideload/"*)
		ok "$1: the $n parts streamed by recovery's unzip from the package: $w" ;;
	*) bad "$1: write path (kind ${kind:-none}): '${w:-none}'" ;;
	esac
	k=$(grep -c ' part [0-9]* end: read back right' $F/$1.mem.log)
	[ "$k" = "$n" ] && ok "$1: each of the $n parts read back from the storage right after it was written" ||
		bad "$1: $k of $n parts read back"
	echo "    (seconds each part took to write: $(sed -n 's/.* part [0-9]* written in \([0-9]*\) s;.*/\1/p' $F/$1.mem.log | tr '\n' ' ')and to read back: $(sed -n 's/.* part [0-9]* end: read back right in \([0-9]*\) s$/\1/p' $F/$1.mem.log | tr '\n' ' '))"
	grep -q ' finish: [0-9]* files of the image read back right from the root$' $F/$1.mem.log &&
		ok "$1: $(grep ' finish: ' $F/$1.mem.log | sed 's/^vibeos [0-9:]* finish: //')" || bad "$1: no files of the image read back"
	[ "$(grep -c ' memory log started ' $F/$1.mem.log)" = "$(grep -c ' memory log stopped$' $F/$1.mem.log)" ] &&
		ok "$1: the memory log stopped as often as it started" || bad "$1: the memory log was left running"
	big=$($SUDO find $3 -xdev -type f -size +$((cb / 2048))k 2> /dev/null | sed "s|^$3/||" | tr '\n' ' ')
	[ -z "$big" ] && ok "$1: nothing of half a part's size left in recovery's /tmp" || bad "$1: in recovery's /tmp: $big"
}

# fullroot DEVICE PAYLOAD: what a one-zip's payload (full-device.sh; PAYLOAD its payload.tar) brings beyond the device
# package's files, in the installed root:
#   1. each path of its divert list (/etc/vibeos/zip-divert.list, "PATH [TO]") holds the zip's copy; where TO is named
#      (a file of a package the system image has installed already) the package's own copy is kept there, with
#      dpkg's md5 (the root's status, else the package's md5sums), and not in /etc/xdg/autostart (systemd's
#      xdg-autostart generator starts every file there, whatever its name)
#   2. each path of its remove list is not in the root
#   3. vibeos-zip-divert, its unit, and the link that starts it before vibeos-device-setup
#   4. the system's directories the payload's tree runs through (/, /etc, /usr ...): 755, as in the image. The
#      installer's toybox tar gives a directory that is there already the archive's mode, and overlay trees checked
#      out 775 made them 775 (the S10e and S20 zips of 2026-12-06)
#   5. Vibe's login entry, where the zip diverts it: Vibe only with Announce calls on, and then in the background
#   6. the S10e: a plain restart starts VibeOS. Its DT gives a restart with no word recovery's magic, so tmpfiles
#      writes "android" to /run/systemd/reboot-param and a system-shutdown hook does where the file is empty; and no
#      /etc/vibeos/android (the power menu's restart into an Android that is gone)
#   7. the Tab S5e: the units its 0.1.8 configuration masks (the modem's, the DSP's, sleep: the zip's overlay) masked,
#      the dconf databases full-device.sh compiled (its keyfiles and the overlay's) in place, and no /etc/vibeos/android
fullroot() {
	local dev=$1 pl=$2 p to m k o n d md h c
	tar -xOf "$pl" ./etc/vibeos/zip-divert.list > $F/zip-divert.list 2> /dev/null || : > $F/zip-divert.list
	tar -xOf "$pl" ./etc/vibeos/zip-remove.list > $F/zip-remove.list 2> /dev/null || : > $F/zip-remove.list
	if [ -s $F/zip-divert.list ] || [ -s $F/zip-remove.list ]; then
		[ "$(rmode /usr/local/sbin/vibeos-zip-divert)" = 755 ] && [ "$(rtype /etc/systemd/system/vibeos-zip-divert.service)" = regular ] &&
			[ "$(rtype /etc/systemd/system/vibeos-device-setup.service.wants/vibeos-zip-divert.service)" = symlink ] &&
			ok "vibeos-zip-divert, its unit, and its link before vibeos-device-setup" ||
			bad "vibeos-zip-divert: the helper, its unit or its link is missing"
		rcat /var/lib/dpkg/status > $F/root-status
	fi
	o=0 n=0
	while read -r p to; do
		case $p in /*) ;; *) continue ;; esac
		n=$((n + 1))
		if [ "$(rcat $p | sha256sum)" != "$(tar -xOf "$pl" .$p 2> /dev/null | sha256sum)" ]; then
			bad "zip-divert: $p is not the zip's copy"; o=1; continue
		fi
		[ -n "$to" ] || continue	# the package's copy goes to PATH.vibeos-deb when the first boot installs it
		case $to in /etc/xdg/autostart/*) bad "zip-divert: the package's $p kept in $to, where the xdg-autostart generator starts it too"; o=1; continue ;; esac
		m=$(awk -v p="$p" '$1 == p && NF == 2 && length($2) == 32 { print $2; exit }' $F/root-status)
		if [ -z "$m" ]; then
			[ -d $F/root-info/info ] || { rm -rf $F/root-info; mkdir -p $F/root-info; rinfo $F/root-info; }
			k=$(cd $F/root-info/info 2> /dev/null && grep -lxF "$p" *.list | head -n 1)
			[ -z "$k" ] || m=$(awk -v p="${p#/}" '$2 == p { print $1; exit }' "$F/root-info/info/${k%.list}.md5sums" 2> /dev/null)
		fi
		if [ -n "$m" ] && [ "$(rcat $to | md5sum | cut -d' ' -f1)" = "$m" ]; then
			ok "zip-divert: $p the zip's, the package's own copy kept in $to (dpkg's md5)"
		else
			bad "zip-divert: $to is not the package's own $p (dpkg's md5: ${m:-none found})"; o=1
		fi
	done < $F/zip-divert.list
	[ $o = 1 ] || [ $n = 0 ] || ok "zip-divert: the zip's copy in each of the $n paths of its list"
	while read -r p to; do
		case $p in /*) [ -z "$(rtype $p)" ] && ok "zip-remove: no $p" || bad "zip-remove: $p is in the root" ;; esac
	done < $F/zip-remove.list
	o=0 n=0
	for d in / /etc /usr /usr/lib /usr/share /usr/bin /usr/sbin /usr/local /usr/local/sbin /usr/local/bin /var /var/lib \
		/var/lib/vibeos /boot /home /etc/systemd /etc/systemd/system /etc/systemd/system.conf.d /etc/xdg /etc/xdg/autostart \
		/etc/tmpfiles.d /etc/vibeos /etc/NetworkManager /etc/modprobe.d /etc/sysctl.d /etc/udev /etc/udev/rules.d \
		/usr/lib/systemd /usr/lib/systemd/system /usr/lib/systemd/system-shutdown /usr/lib/firmware /usr/lib/modules \
		/usr/lib/udev /usr/lib/udev/rules.d; do
		md=$(rmode $d); [ -n "$md" ] || continue
		n=$((n + 1))
		[ "$md" = 755 ] || { bad "$d is $md in the root (755 in the image)"; o=1; }
	done
	[ $o = 1 ] || ok "the system's directories under the payload (/, /etc, /usr and $((n - 3)) more): 755, as in the image"
	n=$(tar -tvf "$pl" | awk '$1 ~ /^d/ && (substr($1, 6, 1) == "w" || substr($1, 9, 1) == "w")' | wc -l)
	[ "$n" = 0 ] || echo "  ($n directories of the payload writable by group or others; full-device.sh lets in only the published package's own)"
	if grep -q '^/etc/xdg/autostart/vibeos.Agent-login.desktop ' $F/zip-divert.list; then
		rcat /etc/xdg/autostart/vibeos.Agent-login.desktop > $F/agent-login.desktop
		grep -q '^Exec=.*announce-calls.*vibeos-vibe --background' $F/agent-login.desktop && grep -qx 'NoDisplay=true' $F/agent-login.desktop &&
			ok "Vibe at the session's start only with Announce calls on, in the background (its introduction waits for the apps)" ||
			bad "Vibe's login entry: $(grep '^Exec=' $F/agent-login.desktop)"
	fi
	if [ "$dev" = s10e ]; then
		h=/usr/lib/systemd/system-shutdown/vibeos-reboot-boot c=/etc/tmpfiles.d/vibeos-reboot-boot.conf
		if [ "$(rmode $h)" = 755 ] && [ "$(rcat $h | sha256sum)" = "$(tar -xOf "$pl" .$h 2> /dev/null | sha256sum)" ] &&
			rcat $c | grep -qx 'f /run/systemd/reboot-param 0644 root root - android'; then
			ok "the S10e's restart: tmpfiles writes android to /run/systemd/reboot-param, the shutdown hook where it is empty"
		else
			bad "no restart fix on the S10e: a restart from VibeOS would start LineageOS recovery (its DT's normal mode is recovery's magic)"
		fi
		[ -z "$(rtype /etc/vibeos/android)" ] && ok "no /etc/vibeos/android (no Android to restart into)" || bad "/etc/vibeos/android is in the root"
	fi
	if [ "$dev" = s5e ]; then
		o=0 n=0
		for u in rmtfs.service hexagonrpcd.service hexagonrpcd-resume.service hexagonrpcd-suspend.service sleep.target \
			suspend.target hibernate.target hybrid-sleep.target suspend-then-hibernate.target droid-juicer.service qcom-modem-setup.service; do
			n=$((n + 1))
			[ "$(rtype /etc/systemd/system/$u)" = symlink ] && rstat /etc/systemd/system/$u | grep -q 'Fast link dest: "/dev/null"' || { bad "$u is not masked"; o=1; }
		done
		[ $o = 1 ] || ok "the Tab S5e's $n masks (/dev/null links)"
		for d in local gdm; do
			[ -n "$(rcat /etc/dconf/db/$d)" ] && [ "$(rcat /etc/dconf/db/$d | sha256sum)" = "$(tar -xOf "$pl" ./etc/dconf/db/$d | sha256sum)" ] &&
				[ "$(rtype /etc/dconf/db/$d.d/04-gts4lv-brightness)" = regular ] &&
				ok "dconf database $d: the payload's, with 04-gts4lv-brightness beside it ($(rcat /etc/dconf/db/$d | sha256sum | cut -c1-16))" ||
				bad "dconf database $d: missing or not the payload's"
		done
		[ -z "$(rtype /etc/vibeos/android)" ] && ok "no /etc/vibeos/android (no Android to restart into)" || bad "/etc/vibeos/android is in the root"
	fi
	if [ "$dev" = nabu ]; then
		# the whole tablet: no restart into LineageOS (slot a has no data left), neither the power menu's nor the app's
		[ -z "$(rtype /etc/vibeos/android)" ] && ok "no /etc/vibeos/android (no Android to restart into)" || bad "/etc/vibeos/android is in the root"
		[ -z "$(rtype /usr/share/applications/top.vibeos.BootAndroid.desktop)" ] && ok "no Android app (top.vibeos.BootAndroid.desktop)" ||
			bad "the Android app's entry is in the root"
	fi
}
