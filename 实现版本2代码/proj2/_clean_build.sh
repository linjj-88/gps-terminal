#!/bin/bash
cp -f /mnt/hgfs/share/mycode/proj2/main.c \
      /mnt/hgfs/share/mycode/proj2/gps_report.c \
      /mnt/hgfs/share/mycode/proj2/net_client.c /tmp/dl/
echo "CP_EXIT=$?"
cd /tmp/dl || exit 1
/usr/local/toolchain/toolchain-4.3.2/bin/arm-none-linux-gnueabi-gcc -static -o keti2 main.c net_client.c gps_report.c -lpthread > /tmp/build_clean.txt 2>&1
echo "EXIT=$?" >> /tmp/build_clean.txt
ls -la keti2 >> /tmp/build_clean.txt 2>&1
md5sum keti2 main.c net_client.c gps_report.c >> /tmp/build_clean.txt
{
  echo "=== fix3-verify 20261229-cleanoutput ==="
  cat /tmp/build_clean.txt
} > /mnt/hgfs/share/mycode/proj2/fix3-verify.txt
echo DONE
