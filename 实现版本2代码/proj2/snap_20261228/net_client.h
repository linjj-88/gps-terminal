#ifndef NET_CLIENT_H
#define NET_CLIENT_H

int net_init(const char *ip, int port);
int net_send_data(unsigned char *buf, int len);
int net_recv_dump(int timeout_ms);
int net_recv_raw(unsigned char *buf, int buflen, int timeout_ms);
void net_deinit(void);

#endif
