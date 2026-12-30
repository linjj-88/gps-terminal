#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include "proto.h"
#include "net_client.h"

#define FRAME_HEAD 0x7E
#define FRAME_TAIL 0x7E

static proto_downlink_cb g_cb;
static unsigned short g_serial;
static unsigned char g_rx[2048];
static int g_rxlen;
static pthread_mutex_t g_txlock = PTHREAD_MUTEX_INITIALIZER;

void proto_init(proto_downlink_cb cb)
{
	g_cb = cb;
	g_serial = 0;
	g_rxlen = 0;
}

unsigned short proto_next_serial(void)
{
	unsigned short s;
	pthread_mutex_lock(&g_txlock);
	s = ++g_serial;
	pthread_mutex_unlock(&g_txlock);
	return s;
}

static unsigned char xor_sum(const unsigned char *p, int n)
{
	unsigned char x = p[0];
	int i;
	for (i = 1; i < n; i++)
		x ^= p[i];
	return x;
}

/* 组帧：raw=消息头+体（不含7E/校验/尾），加校验与转义后发送 */
static int frame_send(const unsigned char *raw, int rawlen)
{
	unsigned char out[1024];
	int i, j = 0;

	if (rawlen + 4 > (int)sizeof(out))
		return -1;

	out[j++] = FRAME_HEAD;
	for (i = 0; i < rawlen; i++) {
		if (raw[i] == 0x7E) { out[j++] = 0x7D; out[j++] = 0x02; }
		else if (raw[i] == 0x7D) { out[j++] = 0x7D; out[j++] = 0x01; }
		else out[j++] = raw[i];
	}
	{
		unsigned char c = xor_sum(raw, rawlen);
		if (c == 0x7E) { out[j++] = 0x7D; out[j++] = 0x02; }
		else if (c == 0x7D) { out[j++] = 0x7D; out[j++] = 0x01; }
		else out[j++] = c;
	}
	out[j++] = FRAME_TAIL;
	{
		int r;
		pthread_mutex_lock(&g_txlock);
		r = net_send_data(out, j);
		pthread_mutex_unlock(&g_txlock);
		return r;
	}
}

/* 头 22 字节：msgid(2)+attr(2)+phone(6)+id(6)+serial(2)+pkg(4) */
extern unsigned char terminal_PHONE[6];
extern unsigned char terminal_ID[6];

static int build_header(unsigned char *h, unsigned short msgid, unsigned short bodylen)
{
	h[0] = msgid >> 8;
	h[1] = msgid & 0xFF;
	h[2] = bodylen >> 8;
	h[3] = bodylen & 0xFF;
	memcpy(h + 4, terminal_PHONE, 6);
	memcpy(h + 10, terminal_ID, 6);
	{
		unsigned short s = proto_next_serial();
		h[16] = s >> 8;
		h[17] = s & 0xFF;
	}
	h[18] = h[19] = h[20] = h[21] = 0;
	return 22;
}

int proto_send_heartbeat(void)
{
	unsigned char raw[32];
	int n = build_header(raw, 0x0002, 0);
	return frame_send(raw, n);
}

int proto_send_ack(unsigned short serial, unsigned short ack_id, unsigned char result)
{
	unsigned char raw[40];
	int n = build_header(raw, 0x0001, 5);
	raw[n++] = serial >> 8;
	raw[n++] = serial & 0xFF;
	raw[n++] = ack_id >> 8;
	raw[n++] = ack_id & 0xFF;
	raw[n++] = result;
	return frame_send(raw, n);
}

int proto_send_temp_ack(unsigned short serial, unsigned char result,
                        short upper, short lower)
{
	unsigned char raw[48];
	int n = build_header(raw, 0x0019, 9);
	raw[n++] = serial >> 8;
	raw[n++] = serial & 0xFF;
	raw[n++] = 0x88; raw[n++] = 0x19;
	raw[n++] = result;
	raw[n++] = (unsigned char)(upper >> 8);
	raw[n++] = (unsigned char)(upper & 0xFF);
	raw[n++] = (unsigned char)(lower >> 8);
	raw[n++] = (unsigned char)(lower & 0xFF);
	return frame_send(raw, n);
}

/* 去转义：in 为 7E...7E 之间内容 */
static int unescape(const unsigned char *in, int inlen, unsigned char *out, int outmax)
{
	int i, j = 0;
	for (i = 0; i < inlen && j < outmax; i++) {
		if (in[i] == 0x7D && i + 1 < inlen) {
			i++;
			out[j++] = (in[i] == 0x02) ? 0x7E : (in[i] == 0x01) ? 0x7D : in[i];
		} else {
			out[j++] = in[i];
		}
	}
	return j;
}

static void dispatch(unsigned char *msg, int len)
{
	unsigned short msgid, serial, bodylen;
	unsigned char *body;
	int hdr = 22;

	if (len < hdr + 2)
		return;
	msgid = (msg[0] << 8) | msg[1];
	bodylen = (msg[2] << 8) | msg[3];
	serial = (msg[16] << 8) | msg[17];
	if (hdr + bodylen + 1 > len)
		return;
	/* 校验：msg[0..hdr+bodylen-1] 异或应等于 msg[hdr+bodylen] */
	if (xor_sum(msg, hdr + bodylen) != msg[hdr + bodylen]) {
		printf("[proto] checksum fail id=%04X\n", msgid);
		return;
	}
	body = msg + hdr;

	printf("[proto] RX id=%04X serial=%u len=%u\n", msgid, serial, bodylen);

	if (msgid == 0x8001) {
		/* 平台通用应答，只打日志：body=流水号(2)+消息ID(2)+结果(1) */
		if (bodylen >= 5)
			printf("[proto] 8001 ack_serial=%u ack_for=%04X result=%u\n",
			       (body[0] << 8) | body[1],
			       (body[2] << 8) | body[3], body[4]);
		return;
	}

	/* 其余下行交回调（含 8811/8812/8813/8816/8817/8818/8819） */
	if (g_cb)
		g_cb((unsigned char)(msgid & 0xFF), body, bodylen, serial);
	/* 除 8819（回0019）外，通用回 0x0001 */
	if (msgid != 0x8819)
		proto_send_ack(serial, msgid, 0);
}

void proto_recv_feed(const unsigned char *data, int len)
{
	int i;

	for (i = 0; i < len; i++) {
		unsigned char b = data[i];
		if (b == FRAME_HEAD) {
			if (g_rxlen > 0) {
				/* 上一帧结束：g_rx 内是头后到尾前内容 */
				unsigned char msg[1024];
				int mlen = unescape(g_rx, g_rxlen, msg, sizeof(msg));
				if (mlen > 0)
					dispatch(msg, mlen);
			}
			g_rxlen = 0; /* 新帧从头后开始 */
			continue;
		}
		if (g_rxlen < (int)sizeof(g_rx))
			g_rx[g_rxlen++] = b;
	}
}
