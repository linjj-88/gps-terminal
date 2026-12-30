CC      = gcc
CROSS   = arm-linux-gcc
CFLAGS  = -O2 -Wall
SRCS    = protocol_test.c gps_report.c net_client.c

test: protocol_test

protocol_test: $(SRCS) net_client.h gprs_uart_show.h
	$(CC) $(CFLAGS) -o $@ $(SRCS)

arm: protocol_test_arm

protocol_test_arm: $(SRCS) net_client.h gprs_uart_show.h
	$(CROSS) $(CFLAGS) -static -o $@ $(SRCS)

clean:
	rm -f protocol_test protocol_test_arm protocol_test.exe terminal_gps keti2

# Windows (MSYS2): make win
win: protocol_test.exe

protocol_test.exe: $(SRCS) net_client.h
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lws2_32

# 板载终端 (VM内: make board, 交叉工具链4.3.2)
TCROSS  = /usr/local/toolchain/toolchain-4.3.2/bin/arm-none-linux-gnueabi-gcc
BSRCS   = terminal_gps.c gps_report.c net_client.c
K2SRCS  = main.c gps_report.c net_client.c

board: terminal_gps keti2

terminal_gps: $(BSRCS) net_client.h gprs_uart_show.h
	$(TCROSS) $(CFLAGS) -static -o $@ $(BSRCS)

keti2: $(K2SRCS) net_client.h gprs_uart_show.h keti2.h
	$(TCROSS) $(CFLAGS) -static -o $@ $(K2SRCS) -lpthread
