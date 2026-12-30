#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#include <time.h>
#include "net_client.h"

extern int Position_Frame_Report(double Latitude, double Longitude, long UTC_Date, double UTC_Time);

#define AT_DEV   "/dev/ttyUSB2"   /* AT口：开GPS */
#define NMEA_DEV "/dev/ttyUSB1"   /* NMEA口 */
#define PLATFORM_IP   "203.0.113.100"
#define PLATFORM_PORT 15343
#define REPORT_SEC    10          /* 10s上报一次 */

static int serial_open(const char *dev, int nonblock)
{
	int fd;
	struct termios t;

	while ((fd = open(dev, O_RDWR | O_NOCTTY | (nonblock ? O_NONBLOCK : 0))) == -1) {
		printf("open %s: %s (retry 1s)\n", dev, strerror(errno));
		sleep(1);
	}
	tcgetattr(fd, &t);
	cfsetispeed(&t, B115200);
	cfsetospeed(&t, B115200);
	t.c_cflag |= (CLOCAL | CREAD);
	t.c_cflag &= ~CSIZE;
	t.c_cflag |= CS8;
	t.c_cflag &= ~PARENB;
	t.c_cflag &= ~CSTOPB;
	t.c_cflag &= ~CRTSCTS;
	t.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);
	t.c_iflag &= ~(IXON | IXOFF | IXANY);
	t.c_oflag = 0;
	tcsetattr(fd, TCSANOW, &t);
	tcflush(fd, TCIOFLUSH);
	return fd;
}

/* $GPRMC/$GNRMC -> ddmm.mmmm / DDMMYY / hhmmss.ss (UTC) */
static int parse_rmc(char *line, double *lat, double *lon, long *date, double *t, char *status)
{
	char *f[20];
	int n = 0;
	char *p;

	p = strchr(line, '$');
	if (p == NULL)
		return -1;
	for (p = strtok(p, ","); p != NULL && n < 20; p = strtok(NULL, ","))
		f[n++] = p;
	if (n < 10)
		return -1;
	if (strcmp(f[0] + 3, "RMC") != 0)
		return -1;
	*status = f[2][0];
	*lat = atof(f[3]);
	*lon = atof(f[5]);
	*t = atof(f[1]);
	*date = atol(f[9]);
	if (f[4][0] == 'S' || f[6][0] == 'W')
		printf("[GPS] warn: S/W hemisphere not supported by frame\n");
	return 0;
}

int main(void)
{
	int atfd, nfd;
	char rx[4096];
	int rxlen = 0;
	double lat = 0.0, lon = 0.0, t = 0.0;
	long date = 0;
	char status = 'V';
	int fix = 0;
	time_t last_print = 0, last_report = 0, last_at = 0;
	time_t now;
	int n;
	char *start, *nl, *dollar;
	int consumed;
	int ret;

	printf("terminal_gps: EC20 GPS -> 0x0200 -> %s:%d\n", PLATFORM_IP, PLATFORM_PORT);

	atfd = serial_open(AT_DEV, 0);
	printf("AT port open, enable GNSS: AT+QGPS=1\n");
	write(atfd, "AT+QGPS=1\r", 10);
	sleep(1);
	n = read(atfd, rx, sizeof(rx) - 1);
	if (n > 0) {
		rx[n] = 0;
		printf("[AT] %s", rx);
	}
	memset(rx, 0, sizeof(rx));

	nfd = serial_open(NMEA_DEV, 1);
	printf("NMEA port open, wait fix...\n");

	if (net_init(PLATFORM_IP, PLATFORM_PORT) != 0)
		printf("[net] not ready yet (4G down?), will retry on report\n");

	while (1) {
		n = read(nfd, rx + rxlen, (int)sizeof(rx) - 1 - rxlen);
		if (n > 0) {
			rxlen += n;
			rx[rxlen] = '\0';
		} else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
			printf("nmea read err: %s\n", strerror(errno));
			sleep(1);
		}

		start = rx;
		while ((nl = strchr(start, '\n')) != NULL) {
			*nl = '\0';
			dollar = strchr(start, '$');
			if (dollar != NULL && strstr(dollar, "RMC") != NULL) {
				if (parse_rmc(dollar, &lat, &lon, &date, &t, &status) == 0) {
					if (status == 'A')
						fix = 1;
					else
						fix = 0;
				}
			}
			start = nl + 1;
		}
		consumed = (int)(start - rx);
		if (consumed > 0) {
			memmove(rx, start, (size_t)(rxlen - consumed));
			rxlen -= consumed;
		}

		now = time(NULL);

		if (now != last_print) {
			last_print = now;
			if (fix) {
				int bh = ((int)t / 10000 + 8) % 24;
				printf("[GPS] fix  UTC %02d:%02d:%02d  Beijing %02d:%02d:%02d  lat=%.6f lon=%.6f date=%06ld\n",
				       (int)t / 10000, ((int)t / 100) % 100, (int)t % 100,
				       bh, ((int)t / 100) % 100, (int)t % 100,
				       (double)(long)(lat / 100.0) + (lat - (double)(long)(lat / 100.0) * 100.0) / 60.0,
				       (double)(long)(lon / 100.0) + (lon - (double)(long)(lon / 100.0) * 100.0) / 60.0,
				       date);
			} else {
				printf("[GPS] no fix yet (status=%c), keep waiting...\n", status);
			}
		}

		if (fix && now - last_report >= REPORT_SEC) {
			last_report = now;
			ret = Position_Frame_Report(lat, lon, date, t);
			printf("[RPT] 0x0200 ret=%d\n", ret);
			net_recv_dump(500);
		}

		if (!fix && now - last_at >= 10) {
			last_at = now;
			write(atfd, "AT+QGPS=1\r", 10);
		}

		usleep(200000);
	}

	return 0;
}
