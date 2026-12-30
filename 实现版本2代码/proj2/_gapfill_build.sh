#!/bin/bash
export PATH=/usr/local/toolchain/toolchain-4.3.2/bin:$PATH
SHARE=/mnt/hgfs/share/mycode/proj2
GCC=/usr/local/toolchain/toolchain-4.3.2/bin/arm-none-linux-gnueabi-gcc
OUT=/tmp/build_gapfill.txt
rm -f $OUT
echo "=== gapfill 20261229 ===" > $OUT
cp -f $SHARE/main.c /tmp/dl/main.c >> $OUT 2>&1; echo "CP_MAIN=$?" >> $OUT
cp -f $SHARE/path01.txt /tmp/dl/path01.txt >> $OUT 2>&1; echo "CP_PATH01=$?" >> $OUT
cp -f $SHARE/main.c.20261229-before-gapfill.bak /tmp/dl/main_old.c >> $OUT 2>&1; echo "CP_BAK=$?" >> $OUT
cp -f $SHARE/net_client.c /tmp/dl/net_client.c >> $OUT 2>&1
cp -f $SHARE/gps_report.c /tmp/dl/gps_report.c >> $OUT 2>&1
cd /tmp/dl || exit 1
$GCC -static -Wall -o keti2 main.c net_client.c gps_report.c -lpthread >> $OUT 2>&1
echo "EXIT=$?" >> $OUT
ls -la keti2 >> $OUT 2>&1
md5sum keti2 main.c path01.txt >> $OUT 2>&1
diff main_old.c main.c > /tmp/diff_gapfill.txt 2>&1
echo "DIFF_EXIT=$?" >> $OUT
echo "DIFF_HUNKS=$(grep -c '^[0-9]' /tmp/diff_gapfill.txt)" >> $OUT
echo "ADDED_LINES=$(grep -c '^>' /tmp/diff_gapfill.txt)" >> $OUT
echo "REMOVED_LINES=$(grep -c '^<' /tmp/diff_gapfill.txt)" >> $OUT
echo "WARN_COUNT=$(grep -c 'warning:' $OUT)" >> $OUT
echo "--- diff hunks ---" >> $OUT
grep -E '^[0-9]' /tmp/diff_gapfill.txt >> $OUT
echo "--- warnings ---" >> $OUT
grep 'warning:' $OUT | head -40 >> $OUT
cp -f $OUT $SHARE/fix3-verify.txt
echo GAPFILL_DONE
