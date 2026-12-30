#include <stdio.h>
#include <string.h>
#include <errno.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
typedef SOCKET sock_t;
#define CLOSE_SOCK closesocket
#define SOCK_INVALID INVALID_SOCKET
static int g_wsa_ready = 0;
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <sys/select.h>
typedef int sock_t;
#define CLOSE_SOCK close
#define SOCK_INVALID (-1)
#endif

#include "net_client.h"
#include <pthread.h>
static pthread_mutex_t g_send_lock = PTHREAD_MUTEX_INITIALIZER;

static sock_t g_sock = SOCK_INVALID;
static char g_ip[64] = "203.0.113.100";
static int g_port = 15343;

static int sock_err(void)
{
#ifdef _WIN32
	return WSAGetLastError();
#else
	return errno;
#endif
}

static int tcp_connect(void)
{
	sock_t fd;
	struct sockaddr_in addr;
	fd_set wset;
	struct timeval tv;
	int err = 0;
	socklen_t elen = sizeof(err);

#ifdef _WIN32
	if (!g_wsa_ready) {
		WSADATA wsa;
		if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
			fprintf(stderr, "[net] WSAStartup failed\n");
			return SOCK_INVALID;
		}
		g_wsa_ready = 1;
	}
#endif

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd == SOCK_INVALID) {
		fprintf(stderr, "[net] socket failed: %d\n", sock_err());
		return SOCK_INVALID;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(g_port);
	if (inet_pton(AF_INET, g_ip, &addr.sin_addr) != 1) {
		fprintf(stderr, "[net] bad ip: %s\n", g_ip);
		CLOSE_SOCK(fd);
		return SOCK_INVALID;
	}

#ifdef _WIN32
	{
		u_long nb = 1;
		ioctlsocket(fd, FIONBIO, &nb);
	}
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		int e = WSAGetLastError();
		if (e != WSAEWOULDBLOCK && e != WSAEINPROGRESS) {
			fprintf(stderr, "[net] connect err: %d\n", e);
			CLOSE_SOCK(fd);
			return SOCK_INVALID;
		}
	}
#else
	{
		int flags = fcntl(fd, F_GETFL, 0);
		fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	}
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 && errno != EINPROGRESS) {
		perror("[net] connect");
		CLOSE_SOCK(fd);
		return SOCK_INVALID;
	}
#endif

	FD_ZERO(&wset);
	FD_SET(fd, &wset);
	tv.tv_sec = 5;
	tv.tv_usec = 0;
	if (select((int)fd + 1, NULL, &wset, NULL, &tv) <= 0) {
		fprintf(stderr, "[net] connect timeout %s:%d\n", g_ip, g_port);
		CLOSE_SOCK(fd);
		return SOCK_INVALID;
	}
	if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&err, &elen) < 0 || err != 0) {
		fprintf(stderr, "[net] connect failed: err=%d\n", err ? err : sock_err());
		CLOSE_SOCK(fd);
		return SOCK_INVALID;
	}

#ifdef _WIN32
	{
		u_long nb = 0;
		DWORD to = 5000;
		int on = 1;
		ioctlsocket(fd, FIONBIO, &nb);
		setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof(on));
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&to, sizeof(to));
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof(to));
	}
#else
	{
		int flags = fcntl(fd, F_GETFL, 0);
		int on = 1;
		struct timeval to = {5, 0};
		fcntl(fd, F_SETFL, flags);
		setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof(to));
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
	}
#endif
	return fd;
}

int net_init(const char *ip, int port)
{
	if (ip != NULL && ip[0] != '\0') {
		strncpy(g_ip, ip, sizeof(g_ip) - 1);
		g_ip[sizeof(g_ip) - 1] = '\0';
	}
	if (port > 0)
		g_port = port;

	if (g_sock != SOCK_INVALID) {
		CLOSE_SOCK(g_sock);
		g_sock = SOCK_INVALID;
	}
	g_sock = tcp_connect();
	if (g_sock == SOCK_INVALID)
		return -1;
	printf("[net] connected %s:%d\n", g_ip, g_port);
	return 0;
}

static int net_send_data_inner(unsigned char *buf, int len)
{
	int sent = 0, n, tries = 0;

	if (buf == NULL || len <= 0)
		return -1;

	if (g_sock == SOCK_INVALID && net_init(NULL, 0) != 0)
		return -1;

	while (sent < len) {
		n = send(g_sock, (const char *)(buf + sent), len - sent, 0);
		if (n <= 0) {
			tries++;
			if (tries > 2) {
				fprintf(stderr, "[net] send failed: %d\n", sock_err());
				CLOSE_SOCK(g_sock);
				g_sock = SOCK_INVALID;
				return -1;
			}
			fprintf(stderr, "[net] send err (%d), reconnect try %d\n", sock_err(), tries);
			CLOSE_SOCK(g_sock);
			g_sock = SOCK_INVALID;
			if (net_init(NULL, 0) != 0)
				return -1;
			continue;
		}
		sent += n;
	}
	printf("[net] sent %d bytes\n", len);
	return 0;
}

int net_send_data(unsigned char *buf, int len)
{
	int r;
	pthread_mutex_lock(&g_send_lock); /* uppath与周期上报帧不交错 */
	r = net_send_data_inner(buf, len);
	pthread_mutex_unlock(&g_send_lock);
	return r;
}
extern int Downlink_Handle(unsigned char *f, int m);
int net_recv_dump(int timeout_ms)
{
	unsigned char rbuf[512];
	struct timeval tv;
	fd_set rset;
	int n;

	if (g_sock == SOCK_INVALID)
		return -1;

	tv.tv_sec = timeout_ms / 1000;
	tv.tv_usec = (timeout_ms % 1000) * 1000;
	FD_ZERO(&rset);
	FD_SET(g_sock, &rset);
	if (select((int)g_sock + 1, &rset, NULL, NULL, &tv) <= 0)
		return 0;

	n = recv(g_sock, (char *)rbuf, sizeof(rbuf), 0);
	if (n <= 0)
		return 0;
	{
		/* 解析平台通用应答 0x8001: 体=应答流水2+应答消息ID2+结果1 */
		unsigned char ub[512];
		int i, m = 0;
		static int ack_ok_printed = 0;
		for (i = 0; i < n && m < (int)sizeof(ub); i++) {
			if (rbuf[i] == 0x7d && i + 1 < n) {
				ub[m++] = (rbuf[i + 1] == 0x02) ? 0x7e : 0x7d;
				i++;
			} else
				ub[m++] = rbuf[i];
		}
		/* 一包可能含多帧: 逐帧切分处理 */
		{
			int off = 0;
			while (off < m) {
				int e;
				while (off < m && ub[off] != 0x7e) off++;
				if (off >= m) break;
				e = off + 1;
				while (e < m && ub[e] != 0x7e) e++;
				if (e >= m) break;
				if (e - off + 1 >= 25 && !(ub[off+1] == 0x80 && ub[off+2] == 0x01))
					Downlink_Handle(ub + off, e - off + 1);
				off = e + 1;
			}
		}
		if (m >= 28 && ub[0] == 0x7e && ub[1] == 0x80 && ub[2] == 0x01) {
			int ack_serial = (ub[23] << 8) | ub[24];
			int ack_msg = (ub[25] << 8) | ub[26];
			int result = ub[27];
			if (result == 0) {
				if (!ack_ok_printed) {
					printf("[平台] 应答成功 (流水=%d 消息=0x%04x)\n", ack_serial, ack_msg);
					fflush(stdout);
					ack_ok_printed = 1;
				}
			} else {
				printf("[平台] 应答失败 流水=%d 消息=0x%04x 结果=%d\n", ack_serial, ack_msg, result);
				fflush(stdout);
			}
		}
	}
	return n;
}

void net_deinit(void)
{
	if (g_sock != SOCK_INVALID) {
		CLOSE_SOCK(g_sock);
		g_sock = SOCK_INVALID;
	}
#ifdef _WIN32
	if (g_wsa_ready) {
		WSACleanup();
		g_wsa_ready = 0;
	}
#endif
}
