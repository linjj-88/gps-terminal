#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#define sleep(x) Sleep((x) * 1000u)
#else
#include <unistd.h>
#endif
#include "net_client.h"

extern int Position_Frame_Report(double Latitude, double Longitude, long UTC_Date, double UTC_Time);

static void usage(const char *p)
{
	printf("usage:\n");
	printf("  %s                          单发一次（当前UTC时间，地大武汉坐标）\n", p);
	printf("  %s lat lon date time        单发一次\n", p);
	printf("  %s lat lon date time sec    循环实时上报（每sec秒，时间自动取当前UTC）\n", p);
}

/* DDMMYY + hhmmss.ss（UTC） */
static void now_utc(long *date, double *t)
{
	time_t s = time(NULL);
	struct tm *u = gmtime(&s);
	*date = (long)u->tm_mday * 10000 + (long)(u->tm_mon + 1) * 100 + (u->tm_year % 100);
	*t = u->tm_hour * 10000.0 + u->tm_min * 100.0 + u->tm_sec;
}

int main(int argc, char *argv[])
{
	/* NMEA ddmm.mmmm 格式（与 gps_report.c 一致）：
	 * 30°31.5814' = 3031.5814, 114°21.7016' = 11421.7016 */
	double lat = 3031.5814;
	double lon = 11421.7016;
	long date;
	double t;
	int interval = 0;
	int ret;

	if (argc == 6) {
		lat = atof(argv[1]);
		lon = atof(argv[2]);
		date = atol(argv[3]);
		t = atof(argv[4]);
		interval = atoi(argv[5]);
	} else if (argc == 5) {
		lat = atof(argv[1]);
		lon = atof(argv[2]);
		date = atol(argv[3]);
		t = atof(argv[4]);
	} else if (argc == 1) {
		now_utc(&date, &t);
	} else {
		usage(argv[0]);
		return 1;
	}

	printf("frame: lat=%.4f lon=%.4f date=%ld time=%.2f%s\n",
	       lat, lon, date, t, interval > 0 ? " (loop)" : "");

	if (net_init("203.0.113.100", 15343) != 0) {
		printf("net_init failed\n");
		return 1;
	}

	if (interval > 0) {
		/* 实时模式：每 interval 秒上报一次，时间用当前UTC */
		for (;;) {
			now_utc(&date, &t);
			ret = Position_Frame_Report(lat, lon, date, t);
			printf("[%ld] report ret=%d\n", (long)time(NULL), ret);
			net_recv_dump(500);
			sleep(interval);
		}
	}

	ret = Position_Frame_Report(lat, lon, date, t);
	printf("Position_Frame_Report ret=%d\n", ret);

	/* 等平台回包 */
	net_recv_dump(1000);

	net_deinit();
	printf("done\n");
	return 0;
}
