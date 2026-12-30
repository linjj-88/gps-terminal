#!/bin/bash
export PATH=/usr/local/toolchain/toolchain-4.3.2/bin:$PATH
SHARE=/mnt/hgfs/share/mycode/proj2
GCC=/usr/local/toolchain/toolchain-4.3.2/bin/arm-none-linux-gnueabi-gcc
OUT=/tmp/build_seg45.txt
rm -f $OUT
echo "=== seg45 20261229 ===" > $OUT
cp -f $SHARE/main.c /tmp/dl/main.c >> $OUT 2>&1; echo "CP_MAIN=$?" >> $OUT
cp -f $SHARE/path01.txt /tmp/dl/path01.txt >> $OUT 2>&1; echo "CP_PATH01=$?" >> $OUT
cp -f $SHARE/main.c.20261229-before-seg45.bak /tmp/dl/main_old.c >> $OUT 2>&1; echo "CP_BAK=$?" >> $OUT
cd /tmp/dl || exit 1
$GCC -static -Wall -o keti2 main.c net_client.c gps_report.c -lpthread >> $OUT 2>&1
echo "EXIT=$?" >> $OUT
ls -la keti2 >> $OUT 2>&1
md5sum keti2 main.c path01.txt >> $OUT 2>&1
diff main_old.c main.c > /tmp/diff_seg45.txt 2>&1
echo "DIFF_EXIT=$?" >> $OUT
echo "DIFF_HUNKS=$(grep -c '^[0-9]' /tmp/diff_seg45.txt)" >> $OUT
echo "ADDED_LINES=$(grep -c '^>' /tmp/diff_seg45.txt)" >> $OUT
echo "REMOVED_LINES=$(grep -c '^<' /tmp/diff_seg45.txt)" >> $OUT
echo "WARN_COUNT=$(grep -c 'warning:' $OUT)" >> $OUT
echo "--- diff ---" >> $OUT
cat /tmp/diff_seg45.txt >> $OUT
echo "--- warnings ---" >> $OUT
grep 'warning:' $OUT | head -40 >> $OUT
cp -f $OUT $SHARE/fix3-verify.txt
echo SEG45_DONE
