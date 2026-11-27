#!/bin/bash
export CAN_DEBUG_LOG="/tmp/can-instance-1.log"
exec /home/kkuhn/qemu_can_arbitrage/build/qemu-system-x86_64 "$@"