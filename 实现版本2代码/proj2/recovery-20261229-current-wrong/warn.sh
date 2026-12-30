#!/bin/bash
export PATH=/usr/local/toolchain/toolchain-4.3.2/bin:/usr/bin:/bin
cd /tmp/dl
GCC=/usr/local/toolchain/toolchain-4.3.2/bin/arm-none-linux-gnueabi-gcc
rm -f warn.txt
for f in main net_client gps_report proto; do
  $GCC -static -Wall -c ${f}.c -o /tmp/dl/${f}.o 2>> warn.txt
done
echo "=== warn lines: $(wc -l < warn.txt) ==="
cat warn.txt
