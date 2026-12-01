#!/bin/bash
# Boot the distribution kernel and exercise the packaged module in a fresh VM.
set -euo pipefail
kernel=${1:?kernel release required}
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
root=$tmp/initramfs
mkdir -p "$root"/{bin,dev,proc,sys,modules}
cp /bin/busybox "$root/bin/"
ln -s busybox "$root/bin/sh"
make -C "/lib/modules/$kernel/build" M="$PWD/tests/clock" modules
cp tests/clock/us122_clock_test.ko "$root/modules/"
cat > "$root/init" <<'INIT'
#!/bin/sh
/bin/busybox --install -s /bin
set -e
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev
while read -r file; do insmod "$file"; done < /load-order
test -d /sys/bus/usb/drivers/snd-usb-tascam122
insmod /modules/us122_clock_test.ko
rmmod us122_clock_test
echo "US122MKII paired URB tests OK"
rmmod snd_usb_tascam122
test ! -d /sys/bus/usb/drivers/snd-usb-tascam122
echo "US122MKII module load and unload OK"
poweroff -f
INIT
chmod 755 "$root/init"
modprobe -S "$kernel" --show-depends snd-usb-tascam122 > "$tmp/deps"
while read -r action path rest; do
    [[ $action == insmod ]] || continue
    dst="/modules/$(basename "${path%%.ko*}").ko"
    case "$path" in
        *.zst) zstd -qd -c "$path" > "$root$dst" ;;
        *.xz)  xz -dc "$path" > "$root$dst" ;;
        *.gz)  gzip -dc "$path" > "$root$dst" ;;
        *.ko)  cp "$path" "$root$dst" ;;
        *) exit 1 ;;
    esac
    echo "$dst" >> "$root/load-order"
done < "$tmp/deps"
(cd "$root" && find . -print0 | cpio --quiet --null -o -H newc | gzip -1) > "$tmp/initrd"
timeout 120 qemu-system-x86_64 -machine accel=tcg -cpu max -m 512 -nodefaults \
    -display none -serial stdio -no-reboot -kernel "/boot/vmlinuz-$kernel" \
    -initrd "$tmp/initrd" -append 'console=ttyS0 rdinit=/init panic=-1 oops=panic' | tee "$tmp/serial"
grep -Fq 'US122MKII module load and unload OK' "$tmp/serial"
grep -Fq 'US122MKII paired URB tests OK' "$tmp/serial"
