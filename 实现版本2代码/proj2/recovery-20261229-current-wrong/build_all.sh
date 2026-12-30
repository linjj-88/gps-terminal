#!/bin/bash
cd /tmp/dl
export PATH=/usr/local/toolchain/toolchain-4.6.4/bin:$PATH
KERNELDIR=/home/linux/workdir/linux-3.4.39
make -C $KERNELDIR M=/tmp/dl CROSS_COMPILE=arm-linux- modules > /tmp/build_ko.txt 2>&1
echo "KO_EXIT=$?" >> /tmp/build_ko.txt
ls -la /tmp/dl/fs6818_pwm.ko >> /tmp/build_ko.txt 2>&1
/usr/local/toolchain/toolchain-4.3.2/bin/arm-none-linux-gnueabi-gcc -static -o /tmp/dl/keti2 /tmp/dl/main.c /tmp/dl/net_client.c /tmp/dl/gps_report.c -lpthread >> /tmp/build_ko.txt 2>&1
echo "KETI_EXIT=$?" >> /tmp/build_ko.txt
ls -la /tmp/dl/keti2 >> /tmp/build_ko.txt 2>&1
echo BUILD_DONE >> /tmp/build_ko.txt
