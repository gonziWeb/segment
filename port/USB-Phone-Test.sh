#!/bin/bash
# SEGMENT - can the console be a USB sound card for a phone (USB gadget, UAC2 / UAC1)?
# 1. Unplug everything from the OTG port, run this from Ports (the screen goes black ~40 s).
# 2. When it starts (about 5 s), plug the phone into the OTG port (USB-C to USB-C) and play music on it.
# Report: ports/segment/usb-phone-test.txt, and a 10 s recording usb-phone.wav if it worked.
# The OTG port goes back to normal at the end (or after a restart).

S=${ESUDO:-sudo}
DIR="$(cd "$(dirname "$0")" && pwd)/segment"
[ -d "$DIR" ] || DIR="$(cd "$(dirname "$0")" && pwd)"
OUT="$DIR/usb-phone-test.txt"
G=/sys/kernel/config/usb_gadget/segment
{
  echo "=== SEGMENT phone (USB gadget audio) test, $(date)"
  uname -a
  echo "=== configfs"; mount | grep -i configfs || $S mount -t configfs none /sys/kernel/config 2>&1; ls /sys/kernel/config/ 2>&1
  echo "=== device controllers (UDC)"; ls /sys/class/udc/ 2>&1
  UDC=$(ls /sys/class/udc/ 2>/dev/null | head -1)
  echo "=== gadget functions in the kernel"
  ls /sys/module/ | grep -iE "usb_f|libcomposite|g_audio|u_audio" 2>&1
  ls /lib/modules/$(uname -r)/kernel/drivers/usb/gadget/function/ 2>/dev/null
  for m in libcomposite usb_f_uac2 usb_f_uac1 u_audio; do $S modprobe $m 2>&1 | head -1; done
  echo "=== existing gadgets"; ls /sys/kernel/config/usb_gadget/ 2>&1
  for g in /sys/kernel/config/usb_gadget/*; do [ -f "$g/UDC" ] && echo "$g UDC=$(cat $g/UDC)"; done
  if [ -z "$UDC" ]; then echo "=== no UDC: the OTG port cannot be a USB device here"; echo "=== end"; exit 0; fi
  # free the port from another gadget (ArkOS may keep one for RNDIS / adb)
  for g in /sys/kernel/config/usb_gadget/*; do [ "$g" != "$G" ] && [ -n "$(cat $g/UDC 2>/dev/null)" ] && echo "freeing $g" && echo "" | $S tee $g/UDC >/dev/null; done
  $S mkdir -p $G && cd $G || { echo "cannot make the gadget"; exit 0; }
  echo 0x1d6b | $S tee idVendor >/dev/null; echo 0x0104 | $S tee idProduct >/dev/null
  $S mkdir -p strings/0x409 configs/c.1/strings/0x409
  echo "SEGMENT" | $S tee strings/0x409/manufacturer >/dev/null
  echo "SEGMENT sampler" | $S tee strings/0x409/product >/dev/null
  echo "audio" | $S tee configs/c.1/strings/0x409/configuration >/dev/null
  F=""
  for fn in uac2 uac1; do
    if $S mkdir functions/$fn.usb0 2>/dev/null; then F=$fn; break; fi
  done
  echo "=== audio function: ${F:-NONE}"
  if [ -z "$F" ]; then echo "(the kernel has no UAC gadget function)"; else
    ls functions/$F.usb0/
    if [ "$F" = uac2 ]; then
      echo 48000 | $S tee functions/uac2.usb0/c_srate >/dev/null; echo 3 | $S tee functions/uac2.usb0/c_chmask >/dev/null
      echo 2 | $S tee functions/uac2.usb0/c_ssize >/dev/null
    fi
    $S ln -s functions/$F.usb0 configs/c.1/ 2>&1
    echo "$UDC" | $S tee UDC >/dev/null 2>&1 && echo "gadget on $UDC"
    sleep 2
    echo "=== sound cards now"; cat /proc/asound/cards; arecord -l 2>&1
    echo "=== plug the phone in now and play music (waiting 15 s)"
    sleep 15
    cat /sys/class/udc/$UDC/state 2>&1
    CARD=$(grep -m1 -iE "uac|gadget|audio" /proc/asound/cards | grep -v rk817 | awk '{print $1}')
    echo "=== recording 10 s from card ${CARD:-?}"
    [ -n "$CARD" ] && arecord -D "hw:$CARD,0" -d 10 -f S16_LE -r 48000 -c 2 "$DIR/usb-phone.wav" 2>&1
    ls -l "$DIR/usb-phone.wav" 2>&1
    echo "" | $S tee UDC >/dev/null 2>&1
    $S rm configs/c.1/$F.usb0 2>/dev/null; $S rmdir functions/$F.usb0 2>/dev/null
  fi
  cd /; $S rmdir $G/configs/c.1/strings/0x409 $G/configs/c.1 $G/strings/0x409 $G 2>/dev/null
  echo "=== end"
} > "$OUT" 2>&1
printf "\033c" > /dev/tty0 2>/dev/null
