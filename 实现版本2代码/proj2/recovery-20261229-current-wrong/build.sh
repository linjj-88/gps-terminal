#!/bin/bash
cd /tmp/dl
/usr/local/toolchain/toolchain-4.3.2/bin/arm-none-linux-gnueabi-gcc -static -o keti2 main.c -lpthread > /tmp/build.txt 2>&1
echo "EXIT=$?" >> /tmp/build.txt
ls -la keti2 >> /tmp/build.txt 2>&1
