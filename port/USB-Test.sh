#!/bin/bash
# SEGMENT - USB test: what the console sees of a USB sound card and a USB MIDI keyboard.
# Plug the device(s) in (OTG adapter, a powered hub for two), then run this from Ports.
# The report goes to ports/segment/usb-test.txt (and a 3 s recording to usb-test.wav if a card records).

DIR="$(cd "$(dirname "$0")" && pwd)/segment"
[ -d "$DIR" ] || DIR="$(cd "$(dirname "$0")" && pwd)"
OUT="$DIR/usb-test.txt"
{
  echo "=== SEGMENT USB test, $(date)"
  echo "=== kernel"; uname -a
  echo "=== USB devices"; (lsusb 2>/dev/null || cat /sys/kernel/debug/usb/devices 2>/dev/null || ls -l /sys/bus/usb/devices/) | head -60
  for d in /sys/bus/usb/devices/*/product; do [ -f "$d" ] && echo "$(dirname "$d" | xargs basename): $(cat "$d")"; done
  echo "=== sound cards"; cat /proc/asound/cards
  echo "=== sound devices"; cat /proc/asound/devices; ls -l /dev/snd/
  echo "=== recording devices"; arecord -l 2>&1
  echo "=== MIDI ports (rawmidi)"; ls -l /dev/snd/midi* 2>&1; amidi -l 2>&1; aconnect -l 2>&1 | head -20
  echo "=== modules"; lsmod 2>/dev/null | grep -iE "snd|usb|midi"
  echo "=== kernel config (usb audio / midi)"; (zcat /proc/config.gz 2>/dev/null | grep -E "SND_USB_AUDIO|SND_RAWMIDI|SND_SEQ|USB_OTG|USB_DWC") || echo "(no /proc/config.gz)"
  echo "=== ALSA config (what the system default output is)"; cat /etc/asound.conf 2>&1 | head -60; cat ~/.asoundrc 2>&1 | head -40; ls -la /home/ark/.asoundrc* /root/.asoundrc* 2>&1
  aplay -l 2>&1; aplay -L 2>&1 | head -30
  echo "=== mixer of the console's card"; amixer -c 0 scontrols 2>&1; amixer -c 0 sget 'Playback Path' 2>&1; amixer sget Playback 2>&1 | tail -3
  echo "=== udev rules about sound / usb audio"; grep -ilE "sound|audio|asound" /etc/udev/rules.d/* /lib/udev/rules.d/* 2>/dev/null; grep -hiE "sound|audio|asound" /etc/udev/rules.d/* 2>/dev/null | head -20
  echo "=== sound test on the default output (2 s)"; timeout 3 speaker-test -t sine -f 440 -l 1 2>&1 | head -8
  echo "=== SEGMENT's log (last run)"; tail -15 "$DIR/log.txt" 2>&1
  echo "=== recent kernel messages"; dmesg 2>/dev/null | grep -iE "usb|audio|midi" | tail -40
  CARD=$(grep -m1 -i "usb" /proc/asound/cards | awk '{print $1}')
  if [ -n "$CARD" ]; then
    echo "=== 3 s recording from card $CARD"
    arecord -D "hw:$CARD,0" -d 3 -f S16_LE -r 44100 -c 2 "$DIR/usb-test.wav" 2>&1 ||
      arecord -D "plughw:$CARD,0" -d 3 -f S16_LE -r 44100 -c 2 "$DIR/usb-test.wav" 2>&1
    ls -l "$DIR/usb-test.wav" 2>&1
  else
    echo "=== no USB sound card seen"
  fi
  if ls /dev/snd/midiC*D* >/dev/null 2>&1; then
    M=$(ls /dev/snd/midiC*D* | head -1)
    echo "=== 5 s of MIDI from $M (play some keys / turn knobs now)"
    timeout 5 cat "$M" | od -An -tx1 | head -20
  fi
  echo "=== end"
} > "$OUT" 2>&1
printf "\033c" > /dev/tty0 2>/dev/null
