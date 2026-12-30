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

#include <pthread.h>
#include "net_client.h"

static sock_t g_sock = SOCK_INVALID;
static char g_ip[64] = "203.0.113.100";
static int g_port = 15343;
static pthread_mutex_t g_sendlock = PTHREAD_MUTEX_INITIALIZER;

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

int net_send_data(unsigned char *buf, int len)
{
	int sent = 0, n, tries = 0;
	int ret = 0;

	if (buf == NULL || len <= 0)
		return -1;

	pthread_mutex_lock(&g_sendlock);

	if (g_sock == SOCK_INVALID && net_init(NULL, 0) != 0) {
		pthread_mutex_unlock(&g_sendlock);
		return -1;
	}

	while (sent < len) {
		n = send(g_sock, (const char *)(buf + sent), len - sent, 0);
		if (n <= 0) {
			tries++;
			if (tries > 2) {
				fprintf(stderr, "[net] send failed: %d\n", sock_err());
				CLOSE_SOCK(g_sock);
				g_sock = SOCK_INVALID;
				pthread_mutex_unlock(&g_sendlock);
				return -1;
			}
			fprintf(stderr, "[net] send err (%d), reconnect try %d\n", sock_err(), tries);
			CLOSE_SOCK(g_sock);
			g_sock = SOCK_INVALID;
			if (net_init(NULL, 0) != 0) {
				pthread_mutex_unlock(&g_sendlock);
				return -1;
			}
			continue;
		}
		sent += n;
	}
	printf("[net] sent %d bytes\n", len);
	pthread_mutex_unlock(&g_sendlock);
	return ret;
}

int net_recv_dump(int timeout_ms)
{
	unsigned char rbuf[512];
	struct timeval tv;
	fd_set rset;
	int n, i;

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

	printf("[net] recv %d bytes: ", n);
	for (i = 0; i < n; i++)
		printf("%02X ", rbuf[i]);
	printf("\n");
	return n;
}

int net_recv_raw(unsigned char *buf, int buflen, int timeout_ms)
{
	struct timeval tv;
	fd_set rset;
	int n;
	sock_t fd;

	if (buf == NULL || buflen <= 0)
		return -1;

	pthread_mutex_lock(&g_sendlock);
	if (g_sock == SOCK_INVALID) {
		/* net_init 不取 g_sendlock，可持锁调用 */
		if (net_init(NULL, 0) != 0) {
			pthread_mutex_unlock(&g_sendlock);
			return -1;
		}
	}
	fd = g_sock;
	pthread_mutex_unlock(&g_sendlock);
	if (fd == SOCK_INVALID)
		return -1;

	tv.tv_sec = timeout_ms / 1000;
	tv.tv_usec = (timeout_ms % 1000) * 1000;
	FD_ZERO(&rset);
	FD_SET(fd, &rset);
	if (select((int)fd + 1, &rset, NULL, NULL, &tv) <= 0)
		return 0;

	n = recv(fd, (char *)buf, buflen, 0);
	if (n <= 0) {
		/* 对端关闭或出错：断开，下轮重连 */
		fprintf(stderr, "[net] recv=%d, disconnect\n", n);
		pthread_mutex_lock(&g_sendlock);
		if (g_sock == fd) {
			CLOSE_SOCK(g_sock);
			g_sock = SOCK_INVALID;
		}
		pthread_mutex_unlock(&g_sendlock);
		return -1;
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
