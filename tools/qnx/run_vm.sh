#!/bin/sh
# Boots the QNX 8.0 VM made by mkqnximage (run from that image's folder, or
# give it as the first argument) headless with KVM: 4 vCPU, 6 GB.
# Every forwarded port is bound to 127.0.0.1 so the unauthenticated UDP
# inputs (vehicle bus 47100, microphone 47300) are not reachable from the
# network. SSH: ssh -p 2222 -i ~/.ssh/id_ed25519 root@127.0.0.1
cd "${1:-.}" || exit 1
[ -f output/ifs.bin ] || { echo "no output/ifs.bin here: run in the mkqnximage folder" >&2; exit 1; }
sg kvm -c 'nohup qemu-system-x86_64 -enable-kvm -cpu host -smp 4 -m 6G -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 -kernel output/ifs.bin -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22,hostfwd=udp:127.0.0.1:47100-:47100,hostfwd=udp:127.0.0.1:47300-:47300 -device virtio-net-pci,netdev=net0 -display none -serial file:output/qemu.out > output/qemu.log 2>&1 & echo $! > output/qemu.pid'
