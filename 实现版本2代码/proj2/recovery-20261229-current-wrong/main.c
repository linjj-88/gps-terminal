#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <termios.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <linux/input.h>
#include <pthread.h>

#include "keti2.h"
#include "net_client.h"
#include "proto.h"

#define LED_MAGIC 'L'
#define LED_ON  _IOW(LED_MAGIC, 0, int)
#define LED_OFF _IOW(LED_MAGIC, 1, int)
#define RED_LED   'r'
#define GREEN_LED 'g'
#define BLUE_LED  'b'

#define ZLG_MAGIC 'F'
#define ZLG_DISP_NUM _IOC(_IOC_WRITE, ZLG_MAGIC, 3, 0)

#define PWM_MAGIC 'K'
#define PWM_ON  _IO(PWM_MAGIC, 0)
#define PWM_OFF _IO(PWM_MAGIC, 1)
#define SET_PRE _IOW(PWM_MAGIC, 2, int)
#define SET_CNT _IOW(PWM_MAGIC, 3, int)

#define IOCTL_MAGIC 'D'
#define DC_MOTOR_ON  _IO(IOCTL_MAGIC, 0)
#define DC_MOTOR_OFF _IO(IOCTL_MAGIC, 1)
#define DC_MOTOR_DIR _IOW(IOCTL_MAGIC, 2, int)
#define DC_MOTOR_RATE _IOW(IOCTL_MAGIC, 3, int)

#define I2C_TIMEOUT  0x0702
#define I2C_RDWR     0x0707

struct i2c_msg_k2 {
	unsigned short addr;
	unsigned short flags;
	unsigned short len;
	unsigned char *buf;
};
struct i2c_rdwr_k2 {
	struct i2c_msg_k2 *msgs;
	int nmsgs;
};

extern int Position_Frame_Report(double Latitude, double Longitude, long UTC_Date, double UTC_Time);

k2_state_t g_k2 = {25.0f, 0, 0, 0, 0, 0, 0, 0, 0, 0};
pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
float g_temp_min = 0.0f, g_temp_max = 40.0f;

static int fd_led = -1, fd_zlg = -1, fd_key = -1;
static int fd_i2c = -1, fd_motor = -1, fd_ir = -1, fd_pwm = -1;

static const unsigned char SEG_DIG[11] = {
	0x3f, 0x06, 0x5b, 0x4f, 0x66,
	0x6d, 0x7d, 0x07, 0x7f, 0x6f, 0x00
};

#define AT_DEV   "/dev/ttyUSB2"
#define NMEA_DEV "/dev/ttyUSB1"
#define PLATFORM_IP   "203.0.113.100"
#define PLATFORM_PORT 15343
#define REPORT_SEC    10

void k2_lock(void) { pthread_mutex_lock(&g_lock); }
void k2_unlock(void) { pthread_mutex_unlock(&g_lock); }

void k2_led(int fd, char color, int on)
{
	int c = color;
	if (fd < 0)
		return;
	ioctl(fd, on ? LED_ON : LED_OFF, &c);
}

void k2_beep(int fd, int on)
{
	static int last = -1;
	if (fd < 0)
		return;
	if (on != last) {
		printf("[蜂鸣器] ioctl %s (fd=%d)\n", on ? "PWM_ON" : "PWM_OFF", fd);
		fflush(stdout);
		last = on;
		ioctl(fd, on ? PWM_ON : PWM_OFF);
	}
}

void k2_seg_show(int fd, const unsigned char *segs, int n)
{
	int i;
	if (fd < 0)
		return;
	for (i = 7; i >= 0; i--)
		ioctl(fd, ZLG_DISP_NUM, 0x00);
	for (i = n - 1; i >= 0; i--)
		ioctl(fd, ZLG_DISP_NUM, segs[i]);
}

static void seg_int(int fd, int v)
{
	unsigned char s[8];
	int n = 0, neg = 0, d;
	if (v < 0) { neg = 1; v = -v; }
	if (v == 0)
		s[n++] = SEG_DIG[0];
	while (v > 0 && n < 8) {
		d = v % 10;
		s[n++] = SEG_DIG[d];
		v /= 10;
	}
	if (neg && n < 8)
		s[n++] = 0x40;
	k2_seg_show(fd, s, n);
}

static void seg_temp(int fd, float t)
{
	unsigned char s[8];
	int n = 0, ip, fp;
	if (t < 0) t = 0;
	ip = (int)t;
	fp = (int)((t - ip) * 10.0f + 0.5f);
	if (fp >= 10) { ip++; fp = 0; }
	if (ip >= 100) ip = 99;
	/* 与 seg_int 一致：低位在前，k2_seg_show 倒序写出 → 屏上从左到右正确 */
	s[n++] = SEG_DIG[fp];
	s[n++] = SEG_DIG[ip % 10] | 0x80;
	if (ip >= 10)
		s[n++] = SEG_DIG[ip / 10];
	k2_seg_show(fd, s, n);
}

/* ---------------- LED status thread ---------------- */
static void msleep(int ms) { usleep(ms * 1000); }

static void *led_thread(void *arg)
{
	time_t t0 = time(NULL);
	(void)arg;
	while (1) {
		int booting, alarm, bad;
		k2_lock();
		booting = !g_k2.boot_done;
		alarm = g_k2.alarm;
		bad = (!g_k2.net_ok || !g_k2.gps_fix);
		k2_unlock();

		if (booting) {
			k2_led(fd_led, GREEN_LED, 1); msleep(200);
			k2_led(fd_led, GREEN_LED, 0); msleep(300);
			if (time(NULL) - t0 >= 5) {
				k2_lock(); g_k2.boot_done = 1; k2_unlock();
			}
			continue;
		}
		if (alarm) {
			k2_led(fd_led, RED_LED, 1);  msleep(100);
			k2_led(fd_led, RED_LED, 0);  msleep(50);
			k2_led(fd_led, RED_LED, 1);  msleep(100);
			k2_led(fd_led, RED_LED, 0);  msleep(50);
			k2_led(fd_led, GREEN_LED, 1); msleep(100);
			k2_led(fd_led, GREEN_LED, 0); msleep(50);
			k2_led(fd_led, GREEN_LED, 1); msleep(100);
			k2_led(fd_led, GREEN_LED, 0); msleep(50);
			k2_led(fd_led, BLUE_LED, 1);  msleep(100);
			k2_led(fd_led, BLUE_LED, 0);  msleep(50);
			k2_led(fd_led, BLUE_LED, 1);  msleep(100);
			k2_led(fd_led, BLUE_LED, 0);  msleep(350);
			continue;
		}
		if (bad) {
			k2_led(fd_led, RED_LED, 1);   msleep(300);
			k2_led(fd_led, RED_LED, 0);   msleep(200);
			k2_led(fd_led, GREEN_LED, 1); msleep(300);
			k2_led(fd_led, GREEN_LED, 0); msleep(200);
			k2_led(fd_led, BLUE_LED, 1);  msleep(300);
			k2_led(fd_led, BLUE_LED, 0);  msleep(200);
			continue;
		}
		k2_led(fd_led, GREEN_LED, 1); msleep(200);
		k2_led(fd_led, GREEN_LED, 0); msleep(1000);
	}
	return NULL;
}

/* ---------------- display thread ---------------- */
#define PAGE_MAX 6
static const char *page_name[PAGE_MAX] = {
	"样品箱温度", "样品箱门", "风扇", "温度报警", "GPS定位", "4G网络"
};

static void page_print(int p)
{
	k2_lock();
	switch (p) {
	case 0: printf("[显示] %s: %.1f C\n", page_name[0], g_k2.temp); break;
	case 1: printf("[显示] %s: %s\n", page_name[1], g_k2.door_open ? "打开" : "关闭"); break;
	case 2: printf("[显示] %s: %s\n", page_name[2], g_k2.fan_on ? "开" : "关"); break;
	case 3: printf("[显示] %s: %s\n", page_name[3], g_k2.temp_alarm ? "越界" : "正常"); break;
	case 4: printf("[显示] %s: %s\n", page_name[4], g_k2.gps_fix ? "已定位" : "无信号"); break;
	case 5: printf("[显示] %s: %s\n", page_name[5], g_k2.net_ok ? "已连接" : "无网络"); break;
	}
	k2_unlock();
	fflush(stdout);
}

static void page_draw(int p)
{
	k2_lock();
	switch (p) {
	case 0: seg_temp(fd_zlg, g_k2.temp); break;
	case 1: seg_int(fd_zlg, g_k2.door_open); break;
	case 2: seg_int(fd_zlg, g_k2.fan_on); break;
	case 3: seg_int(fd_zlg, g_k2.temp_alarm); break;
	case 4: seg_int(fd_zlg, g_k2.gps_fix); break;
	case 5: seg_int(fd_zlg, g_k2.net_ok); break;
	}
	k2_unlock();
}

#define KEY_PREV 0x03
#define KEY_NEXT_CODE 0xf7

static void *disp_thread(void *arg)
{
	struct input_event ev;
	int page = 0, manual = 1;
	time_t last_key = time(NULL), last_cycle = time(NULL);
	(void)arg;

	while (1) {
		fd_set rfds;
		struct timeval tv;
		int r;

		FD_ZERO(&rfds);
		if (fd_key >= 0)
			FD_SET(fd_key, &rfds);
		tv.tv_sec = 0;
		tv.tv_usec = 200000;
		r = select(fd_key >= 0 ? fd_key + 1 : 0, &rfds, NULL, NULL, &tv);
		if (r > 0 && FD_ISSET(fd_key, &rfds)) {
			if (read(fd_key, &ev, sizeof(ev)) == sizeof(ev) &&
			    ev.type == EV_KEY && ev.value == 1) {
				printf("[KEY] code=0x%02x (%d)\n", ev.code, ev.code);
				fflush(stdout);
				if (ev.code == KEY_PREV) {
					page = (page + PAGE_MAX - 1) % PAGE_MAX;
					manual = 1;
					last_key = time(NULL);
					page_print(page);
					page_draw(page);
					fflush(stdout);
				} else {
					/* 其余键（含 KEY_NEXT_CODE=0xf7 及数字键）都翻下一页 */
					page = (page + 1) % PAGE_MAX;
					manual = 1;
					last_key = time(NULL);
					page_print(page);
					page_draw(page);
					fflush(stdout);
				}
			}
		}

		if (manual && time(NULL) - last_key >= 10) {
			manual = 0;
			last_cycle = time(NULL); /* 进入自动轮显，从现在起计3秒 */
		}

		if (!manual && time(NULL) - last_cycle >= 3) {
			last_cycle = time(NULL);
			page = (page + 1) % PAGE_MAX;
			page_draw(page);
		}
	}
	return NULL;
}

/* ---------------- temperature thread ---------------- */
static float lm75_read(void)
{
	struct i2c_rdwr_k2 data;
	struct i2c_msg_k2 msgs[2];
	unsigned char wbuf[1], rbuf[2];
	short raw;
	int ret;

	if (fd_i2c < 0)
		return -1000.0f;
	msgs[0].addr = 0x4f; msgs[0].flags = 0; msgs[0].len = 1; msgs[0].buf = wbuf;
	msgs[1].addr = 0x4f; msgs[1].flags = 1; msgs[1].len = 2; msgs[1].buf = rbuf;
	wbuf[0] = 0x00; rbuf[0] = 0; rbuf[1] = 0;
	data.msgs = msgs; data.nmsgs = 2;
	ret = ioctl(fd_i2c, I2C_RDWR, (unsigned long)&data);
	if (ret < 0)
		return -1000.0f;
	raw = (short)((rbuf[0] << 8) | rbuf[1]);
	return raw / 256.0f;
}

static void fan_set(int on)
{
	int rate = 0x80;
	int dir = 1;
	if (fd_motor < 0)
		return;
	if (on) {
		ioctl(fd_motor, DC_MOTOR_RATE, &rate);
		ioctl(fd_motor, DC_MOTOR_ON);
		ioctl(fd_motor, DC_MOTOR_DIR, &dir);
		printf("[风扇] ON rate=0x%x dir=%d\n", rate, dir);
		fflush(stdout);
	} else {
		ioctl(fd_motor, DC_MOTOR_OFF);
		printf("[风扇] OFF\n");
		fflush(stdout);
	}
}

static void *temp_thread(void *arg)
{
	(void)arg;
	while (1) {
		float t = lm75_read();
		int alarm = 0, fan;
		if (t > -900.0f) {
			k2_lock();
			g_k2.temp = t;
			k2_unlock();
		}
		k2_lock();
		fan = g_k2.fan_on;
		k2_unlock();
		if (t > -900.0f) {
			float tmin, tmax;
			k2_lock();
			tmin = g_temp_min;
			tmax = g_temp_max;
			k2_unlock();
			if (t > tmax || t < tmin)
				alarm = 1;
			if (t > tmax && !fan) {
				fan_set(1);
				k2_lock(); g_k2.fan_on = 1; g_k2.report_now = 1; k2_unlock();
				printf("[温度] %.1f C 越界，风扇开\n", t);
			} else if (t <= tmax - 2 && t >= tmin && fan) {
				fan_set(0);
				k2_lock(); g_k2.fan_on = 0; g_k2.report_now = 1; k2_unlock();
				printf("[温度] %.1f C 回落，风扇关\n", t);
			}
			k2_lock();
			if (g_k2.temp_alarm != alarm)
				g_k2.report_now = 1;
			g_k2.temp_alarm = alarm;
			g_k2.alarm = alarm || g_k2.door_alarm;
			k2_unlock();
			if (alarm)
				printf("[温度] %.1f C 越界报警!\n", t);
		}
		sleep(1);
	}
	return NULL;
}

/* ---------------- door: IR poll + logic ---------------- */
static void *ir_thread(void *arg)
{
	int v = -1, last = -1;
	int tick = 0;
	(void)arg;
	while (1) {
		if (fd_ir >= 0) {
			int n = read(fd_ir, &v, sizeof(v));
			if (n > 0 && v >= 0) {
				if (v != last) {
					k2_lock();
					g_k2.door_open = v ? 0 : 1;
					g_k2.report_now = 1;
					k2_unlock();
					printf("[光电] raw=%d -> 门%s\n", v, v ? "关闭" : "打开");
					fflush(stdout);
					last = v;
				}
				/* 每10次(~1s)打印一次原始值，确认电平是否变化 */
				tick++;
				if (tick >= 10) {
					tick = 0;
					printf("[光电] 心跳 raw=%d\n", v);
					fflush(stdout);
				}
			}
		}
		usleep(50000);
	}
	return NULL;
}

static void *door_thread(void *arg)
{
	int open_sec = 0;
	int last_state = -1;
	(void)arg;
	while (1) {
		int door;
		k2_lock();
		door = g_k2.door_open;
		k2_unlock();
		if (door != last_state) {
			printf("[箱门] 光电开关: %s\n", door ? "打开" : "关闭");
			fflush(stdout);
			last_state = door;
			open_sec = 0;
		} else if (door == 0) {
			/* 关闭状态每5秒报一次心跳，确认线程活着 */
			static int hb = 0;
			hb++;
			if (hb >= 5) {
				hb = 0;
				printf("[箱门] 光电开关: 关闭 (运行中)\n");
				fflush(stdout);
			}
		}
		/* 门关闭 → 解除门相关报警（含平台0x8811下发的），协议：bit22=0后解除 */
		if (!door) {
			int was;
			k2_lock();
			was = g_k2.door_alarm;
			g_k2.door_alarm = 0;
			g_k2.alarm = g_k2.temp_alarm || g_k2.door_alarm;
			if (was) g_k2.report_now = 1;
			k2_unlock();
			if (was) {
				printf("[箱门] 已关闭，报警解除\n");
				fflush(stdout);
			}
		}
		if (door) {
			open_sec++;
			if (open_sec <= DOOR_TIMEOUT || open_sec % 10 == 0)
				printf("[箱门] 已打开 %d/%d 秒\n", open_sec, DOOR_TIMEOUT);
			fflush(stdout);
			if (open_sec >= DOOR_TIMEOUT) {
				k2_lock();
				if (!g_k2.door_alarm) {
					g_k2.door_alarm = 1;
					g_k2.alarm = g_k2.temp_alarm || g_k2.door_alarm;
					g_k2.report_now = 1;
					printf("[箱门] 打开超过%d秒未关，蜂鸣器报警!\n", DOOR_TIMEOUT);
					fflush(stdout);
				}
				k2_unlock();
			}
		}
		sleep(1);
	}
	return NULL;
}

/* ---------------- sound thread ---------------- */
static void *sound_thread(void *arg)
{
	(void)arg;
	while (1) {
		int alarm;
		k2_lock();
		/* 温度越界 或 门开超30秒 → 蜂鸣器报警 */
		alarm = g_k2.temp_alarm || g_k2.door_alarm;
		k2_unlock();
		k2_beep(fd_pwm, alarm);
		sleep(1);
	}
	return NULL;
}

/* ---------------- GPS + report thread ---------------- */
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
	return 0;
}

static void *report_thread(void *arg)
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
	int n, ret;
	char *start, *nl, *dollar;
	int consumed;
	(void)arg;

	printf("keti2: GPS -> 0x0200 -> %s:%d\n", PLATFORM_IP, PLATFORM_PORT);

	atfd = serial_open(AT_DEV, 0);
	write(atfd, "AT+QGPS=1\r", 10);
	sleep(1);
	n = read(atfd, rx, sizeof(rx) - 1);
	if (n > 0) { rx[n] = 0; printf("[AT] %s", rx); }
	memset(rx, 0, sizeof(rx));

	nfd = serial_open(NMEA_DEV, 1);

	if (net_init(PLATFORM_IP, PLATFORM_PORT) == 0) {
		k2_lock(); g_k2.net_ok = 1; k2_unlock();
	} else {
		k2_lock(); g_k2.net_ok = 0; k2_unlock();
		printf("[net] not ready, will retry on report\n");
	}

	while (1) {
		n = read(nfd, rx + rxlen, (int)sizeof(rx) - 1 - rxlen);
		if (n > 0) {
			rxlen += n;
			rx[rxlen] = '\0';
		} else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
			sleep(1);
		}

		start = rx;
		while ((nl = strchr(start, '\n')) != NULL) {
			*nl = '\0';
			dollar = strchr(start, '$');
			if (dollar != NULL && strstr(dollar, "RMC") != NULL) {
				if (parse_rmc(dollar, &lat, &lon, &date, &t, &status) == 0) {
					fix = (status == 'A');
				}
			}
			start = nl + 1;
		}
		consumed = (int)(start - rx);
		if (consumed > 0) {
			memmove(rx, start, (size_t)(rxlen - consumed));
			rxlen -= consumed;
		}
		/* 缓冲将满且无换行 → 丢弃垃圾，防卡死 */
		if (rxlen > (int)sizeof(rx) - 256) {
			printf("[GPS] rx缓冲溢出，清空\n");
			rxlen = 0;
		}

		k2_lock();
		g_k2.gps_fix = fix;
		k2_unlock();

		now = time(NULL);
		if (fix && now - last_print >= 5) {
			last_print = now;
			printf("[GPS] fix UTC %02d:%02d:%02d lat=%.6f lon=%.6f\n",
			       (int)t / 10000, ((int)t / 100) % 100, (int)t % 100,
			       (double)(long)(lat / 100.0) + (lat - (double)(long)(lat / 100.0) * 100.0) / 60.0,
			       (double)(long)(lon / 100.0) + (lon - (double)(long)(lon / 100.0) * 100.0) / 60.0);
		}

		if (fix && now - last_report >= REPORT_SEC) {
			last_report = now;
			k2_lock(); g_k2.report_now = 0; k2_unlock();
			ret = Position_Frame_Report(lat, lon, date, t);
			printf("[RPT] 0x0200 ret=%d\n", ret);
			if (ret == 1) {
				k2_lock(); g_k2.net_ok = 1; k2_unlock();
			} else {
				k2_lock(); g_k2.net_ok = 0; k2_unlock();
			}
		} else if (fix) {
			/* 状态位变化立即上报（协议要求） */
			int rn = 0;
			k2_lock();
			rn = g_k2.report_now;
			g_k2.report_now = 0;
			k2_unlock();
			if (rn) {
				ret = Position_Frame_Report(lat, lon, date, t);
				printf("[RPT] state-change 0x0200 ret=%d\n", ret);
				last_report = time(NULL);
			}
		}

		if (!fix && now - last_at >= 10) {
			last_at = now;
			write(atfd, "AT+QGPS=1\r", 10);
		}
		usleep(200000);
	}
	return NULL;
}

/* ---------------- commands ---------------- */
static void cmd_help(void)
{
	printf("支持的命令:\n");
	printf("  help 或 ?            显示本程序支持的所有命令及参数格式\n");
	printf("  info                 查看程序当前各传感器当前值\n");
	printf("  threshold <最低> <最高>  设置温度报警阈值(℃), 如: threshold 5 25\n");
	printf("  uppath <坐标文件名>  上传历史路径(支持 纬度,经度 或 轨迹 日期 时间 经度 纬度 格式)\n");
	printf("  示例: uppath path_sample.txt  /  uppath track_museum.txt\n");
}

static void cmd_info(void)
{
	k2_lock();
	printf("==== 传感器当前状态 ====\n");
	printf("样品箱温度: %.1f C  (限值 %.1f~%.1f)\n", g_k2.temp, g_temp_min, g_temp_max);
	printf("样品箱门  : %s\n", g_k2.door_open ? "打开" : "关闭");
	printf("风扇      : %s\n", g_k2.fan_on ? "开" : "关");
	printf("温度报警  : %s\n", g_k2.temp_alarm ? "越界" : "正常");
	printf("门报警    : %s\n", g_k2.door_alarm ? "触发" : "解除");
	printf("GPS       : %s\n", g_k2.gps_fix ? "已定位" : "无信号");
	printf("4G网络    : %s\n", g_k2.net_ok ? "已连接" : "无网络");
	printf("总报警    : %s\n", g_k2.alarm ? "是" : "否");
	printf("协议      : 心跳30s / 0x0200 10s / 下行已启用\n");
	k2_unlock();
}

static double dec_to_ddmm(double dec)
{
	int deg = (int)dec;
	double min = (dec - deg) * 60.0;
	return deg * 100.0 + min;
}

static void cmd_uppath(const char *fname)
{
	FILE *fp;
	char line[256];
	char fpath[512];
	int cnt = 0;

	if (fname == NULL || *fname == '\0') {
		printf("用法: uppath <坐标文件名>\n");
		return;
	}
	if (fname[0] == '/' || (fname[0] == '.' && fname[1] == '/'))
		snprintf(fpath, sizeof(fpath), "%s", fname);
	else
		snprintf(fpath, sizeof(fpath), "./%s", fname);

	fp = fopen(fpath, "r");
	if (fp == NULL) {
		printf("打开文件失败: %s\n", fpath);
		return;
	}
	printf("[uppath] 开始上传 %s\n", fpath);
	while (fgets(line, sizeof(line), fp)) {
		double dla, dlo, dd = 0, tt = 0;
		long date;
		int n;
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (*p == '#' || *p == '\n' || *p == '\r' || *p == '\0')
			continue;

		/* 格式A: 轨迹文件 日期 时间 经度 纬度 ... （空格分隔，含表头；日期=YYMMDD） */
		{
			long td = 0, tm = 0;
			double lo2 = 0, la2 = 0;
			if (sscanf(p, "%ld %ld %lf %lf", &td, &tm, &lo2, &la2) == 4
			    && td > 200000 && td < 999999
			    && lo2 > 70 && lo2 < 145 && la2 > 3 && la2 < 55) {
				long yy = td / 10000, mm = (td / 100) % 100, dd = td % 100;
				date = dd * 10000 + mm * 100 + yy;	/* YYMMDD -> DDMMYY */
				tt = (double)tm;
				dlo = lo2;
				dla = la2;
				Position_Frame_Report(dec_to_ddmm(dla), dec_to_ddmm(dlo), date, tt);
				cnt++;
				printf("[uppath] %d(trk): (%.6f, %.6f)\n", cnt, dla, dlo);
				usleep(200000);
				continue;
			}
		}

		/* 格式B: 纬度,经度[,ddmmyy,hhmmss] */
		n = sscanf(p, "%lf,%lf,%lf,%lf", &dla, &dlo, &dd, &tt);
		if (n < 2)
			continue;
		if (n >= 4) {
			date = (long)dd;
		} else {
			time_t now = time(NULL);
			struct tm *u = gmtime(&now);
			date = (long)(u->tm_mday) * 10000 + (long)(u->tm_mon + 1) * 100 + (long)(u->tm_year % 100);
			tt = (double)(u->tm_hour) * 10000 + (double)(u->tm_min) * 100 + (double)(u->tm_sec);
		}
		Position_Frame_Report(dec_to_ddmm(dla), dec_to_ddmm(dlo), date, tt);
		cnt++;
		printf("[uppath] %d: (%.6f, %.6f)\n", cnt, dla, dlo);
		usleep(200000);
	}
	fclose(fp);
	printf("[uppath] 完成，共上传 %d 个坐标\n", cnt);
}

static void *cmd_thread(void *arg)
{
	char buf[512];
	(void)arg;
	printf("命令行就绪，输入 help 查看命令\n");
	while (1) {
		if (fgets(buf, sizeof(buf), stdin) == NULL)
			break;
		buf[strcspn(buf, "\r\n")] = '\0';
		if (buf[0] == '\0')
			continue;
		if (!strcmp(buf, "help") || !strcmp(buf, "?"))
			cmd_help();
		else if (!strcmp(buf, "info"))
			cmd_info();
		else if (!strncmp(buf, "threshold", 9) || !strncmp(buf, "th ", 3)) {
			float a, b;
			const char *p = (!strncmp(buf, "threshold", 9)) ? buf + 9 : buf + 2;
			if (sscanf(p, "%f %f", &a, &b) == 2 && a < b) {
				k2_lock();
				g_temp_min = a;
				g_temp_max = b;
				k2_unlock();
				printf("[阈值] 温度报警范围改为: %.1f ~ %.1f C\n", a, b);
			} else {
				printf("用法: threshold <最低> <最高>  例: threshold 5 25\n");
			}
		}
		else if (!strncmp(buf, "uppath", 6)) {
			char *p = buf + 6;
			while (*p == ' ' || *p == '\t') p++;
			cmd_uppath(p);
		} else
			printf("未知命令: %s (输入 help 查看帮助)\n", buf);
	}
	return NULL;
}

/* ---------------- init ---------------- */
static int open_dev(const char *path, int flags)
{
	int fd = open(path, flags);
	if (fd < 0)
		printf("[init] %s: %s\n", path, strerror(errno));
	return fd;
}

static void on_exit_sig(int sig)
{
	(void)sig;
	if (fd_pwm >= 0) {
		ioctl(fd_pwm, PWM_OFF);
		close(fd_pwm);
		fd_pwm = -1;
	}
	if (fd_motor >= 0) {
		ioctl(fd_motor, DC_MOTOR_OFF);
		close(fd_motor);
		fd_motor = -1;
	}
	if (fd_led >= 0) {
		k2_led(fd_led, RED_LED, 0);
		k2_led(fd_led, GREEN_LED, 0);
		k2_led(fd_led, BLUE_LED, 0);
		close(fd_led);
		fd_led = -1;
	}
	_exit(0);
}

/* ---------------- protocol downlink ---------------- */
static void on_downlink(unsigned char msgid, const unsigned char *body,
                        int blen, unsigned short serial)
{
	(void)serial;
	switch (msgid) {
	case 0x11: /* 0x8811 平台下发样品箱门开报警 */
		if (blen >= 1) {
			printf("[DL] 0x8811 门开报警=%u\n", body[0]);
			k2_lock();
			g_k2.door_alarm = body[0] ? 1 : 0;
			g_k2.alarm = g_k2.temp_alarm || g_k2.door_alarm;
			g_k2.report_now = 1;
			k2_unlock();
		}
		break;
	case 0x12: /* 0x8812 风扇开关 */
		if (blen >= 1) {
			printf("[DL] 0x8812 风扇=%u\n", body[0]);
			fan_set(body[0] ? 1 : 0);
			k2_lock();
			g_k2.fan_on = body[0] ? 1 : 0;
			g_k2.report_now = 1;
			k2_unlock();
		}
		break;
	case 0x13: /* 0x8813 电话号码 */
		if (blen >= 12)
			printf("[DL] 0x8813 电话=%.12s\n", (const char *)body);
		break;
	case 0x16: /* 0x8816 准入应答 */
		if (blen >= 1) {
			printf("[DL] 0x8816 准入=%u\n", body[0]);
			k2_lock();
			if (body[0]) g_k2.boot_done = 1;
			k2_unlock();
		}
		break;
	case 0x17: /* 0x8817 解锁/锁车 */
		if (blen >= 1)
			printf("[DL] 0x8817 %s\n", body[0] ? "解锁" : "锁车");
		break;
	case 0x18: /* 0x8818 疲劳/野外超时 */
		if (blen >= 1) {
			printf("[DL] 0x8818 作业状态=%u\n", body[0]);
			k2_lock();
			g_k2.door_alarm = (body[0] != 0); /* 复用报警链路蜂鸣 */
			g_k2.alarm = g_k2.temp_alarm || g_k2.door_alarm;
			g_k2.report_now = 1;
			k2_unlock();
		}
		break;
	case 0x19: { /* 0x8819 温度阈值：WORD上限 WORD下限, 1/100℃ 有符号 */
		short up, lo, cur_up, cur_lo;
		if (blen < 4) break;
		up = (short)((body[0] << 8) | body[1]);
		lo = (short)((body[2] << 8) | body[3]);
		printf("[DL] 0x8819 阈值 %.2f ~ %.2f\n", up / 100.0, lo / 100.0);
		if (up > lo) {
			k2_lock();
			g_temp_min = lo / 100.0f;
			g_temp_max = up / 100.0f;
			k2_unlock();
			proto_send_temp_ack(serial, 0, up, lo);
		} else {
			k2_lock();
			cur_up = (short)(g_temp_max * 100);
			cur_lo = (short)(g_temp_min * 100);
			k2_unlock();
			proto_send_temp_ack(serial, 1, cur_up, cur_lo);
		}
		break;
	}
	default:
		printf("[DL] 未处理下行 id=0x88%02X len=%d\n", msgid, blen);
		break;
	}
}

/* 收流线程：持续喂协议解析器 */
static void *net_rx_thread(void *arg)
{
	unsigned char buf[512];
	int n;
	(void)arg;
	for (;;) {
		n = net_recv_raw(buf, sizeof(buf), 500);
		if (n > 0)
			proto_recv_feed(buf, n);
		else if (n < 0)
			sleep(2);	/* 连接失败退避，防刷屏 */
	}
	return NULL;
}

/* 心跳线程：空闲30秒发一次 0x0002 */
static void *hb_thread(void *arg)
{
	(void)arg;
	sleep(3);
	for (;;) {
		if (proto_send_heartbeat() == 0)
			printf("[HB] 0x0002 sent\n");
		sleep(30);
	}
	return NULL;
}

int main(void)
{
	pthread_t tid;
	int pre = 255, div;

	signal(SIGINT, on_exit_sig);
	signal(SIGTERM, on_exit_sig);

	printf("地质样品运输监控终端 (课题2) 启动\n");

	proto_init(on_downlink);

	fd_led   = open_dev(DEV_LED, O_RDWR);
	fd_zlg   = open_dev(DEV_ZLG, O_RDWR);
	fd_key   = open_dev(DEV_KEY, O_RDONLY);
	fd_i2c   = open_dev(DEV_I2C, O_RDWR);
	fd_motor = open_dev(DEV_MOTOR, O_RDWR);
	fd_ir    = open_dev(DEV_IR, O_RDWR);
	fd_pwm   = open_dev(DEV_PWM, O_RDWR | O_NONBLOCK);
	printf("[init] fd_ir=%d fd_pwm=%d fd_motor=%d\n", fd_ir, fd_pwm, fd_motor);
	fflush(stdout);
	if (fd_i2c >= 0) {
		ioctl(fd_i2c, I2C_TIMEOUT, 1);
		ioctl(fd_i2c, 0x0701, 2);
	}
	if (fd_pwm >= 0) {
		ioctl(fd_pwm, SET_PRE, &pre);
		div = (0x4200000 / 256 / 4) / 2000;
		ioctl(fd_pwm, SET_CNT, &div);
		k2_beep(fd_pwm, 0);
	}
	if (fd_motor >= 0)
		ioctl(fd_motor, DC_MOTOR_OFF);

	pthread_create(&tid, NULL, led_thread, NULL);
	pthread_create(&tid, NULL, disp_thread, NULL);
	pthread_create(&tid, NULL, temp_thread, NULL);
	pthread_create(&tid, NULL, ir_thread, NULL);
	pthread_create(&tid, NULL, door_thread, NULL);
	pthread_create(&tid, NULL, sound_thread, NULL);
	pthread_create(&tid, NULL, report_thread, NULL);
	pthread_create(&tid, NULL, net_rx_thread, NULL);
	pthread_create(&tid, NULL, hb_thread, NULL);

	cmd_thread(NULL);
	return 0;
}
