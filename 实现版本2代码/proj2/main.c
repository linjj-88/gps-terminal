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
#include <sys/time.h>
#include <linux/input.h>
#include <pthread.h>

#include "keti2.h"
#include "net_client.h"

#define LED_MAGIC 'L'
#define LED_ON  _IOW(LED_MAGIC, 0, int)
#define LED_OFF _IOW(LED_MAGIC, 1, int)
#define RED_LED   'r'
#define GREEN_LED 'b'  /* 物理绿灯=驱动'b'(GPIOE13),驱动命名与物理颜色相反 */
#define BLUE_LED  'g'  /* 物理蓝灯=驱动'g'(GPB12) */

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
extern int Heartbeat_Frame_Report(void);

k2_state_t g_k2 = {25.0f, 0, 0, 0, 0, 0, 0, 0, 0};
pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
float g_temp_min = 0.0f, g_temp_max = 30.0f;
double g_mileage_km = 0.0;
int g_plat_door_alarm = 0;
int g_plat_fan = -1;
int g_plat_fatigue = 0;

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

static char g_printk_saved[64] = "";
static void printk_quiet(void)
{
	FILE *fp = fopen("/proc/sys/kernel/printk", "r");
	if (fp) {
		if (!fgets(g_printk_saved, sizeof(g_printk_saved), fp))
			g_printk_saved[0] = '\0';
		fclose(fp);
	}
	fp = fopen("/proc/sys/kernel/printk", "w");
	if (fp) { fputs("1 4 1 7\n", fp); fclose(fp); }
}
static void printk_restore(void)
{
	FILE *fp;
	if (!g_printk_saved[0])
		return;
	fp = fopen("/proc/sys/kernel/printk", "w");
	if (fp) { fputs(g_printk_saved, fp); fclose(fp); }
}

/* 静音序列：把 PWM 输出停在定时器起始的高电平上。
 * 驱动侧 SET_PRE 是空操作，实际预分频=1、再 1/4 分频，div=128 时
 * TCNTB2 = 128<<5 = 4096，约 2kHz（可闻）。
 * 顺序 PWM_OFF -> SET_CNT(128) -> PWM_ON -> 立即 PWM_OFF：先停定时器，
 * 重装计数，从相位起点启动后立刻停住，输出保持起始高电平，不随相位翻转。 */
static void pwm_silence(int fd)
{
	int div = 128;
	if (fd < 0)
		return;
	ioctl(fd, PWM_OFF);
	ioctl(fd, SET_CNT, &div);
	ioctl(fd, PWM_ON);
	ioctl(fd, PWM_OFF);
}

void k2_beep(int fd, int on)
{
	static int last = -1;
	int div = 128;		/* TCNTB2=4096 -> 约 2kHz */
	if (fd < 0)
		return;
	if (on != last) {
		if (on) {
			ioctl(fd, SET_CNT, &div);
			ioctl(fd, PWM_ON);
			printf("[蜂鸣器] 开 (SET_CNT div=128/TCNT=4096 约2kHz, 发PWM_ON, fd=%d)\n",
			       fd);
		} else {
			pwm_silence(fd);
			printf("[蜂鸣器] 关 (发PWM_OFF+SET_CNT128+PWM_ON+PWM_OFF, 停在起始高电平静音, fd=%d)\n",
			       fd);
		}
		fflush(stdout);
		last = on;
	}
}

void k2_seg_show(int fd, const unsigned char *segs, int n)
{
	/* 直写 ZLG72128 DpRam0~7(0x10起, I2C地址0x30)整屏刷新.
	 * 驱动ioctl是滚动移位且首位为0时不移位, 空格(0x00)会造成错位/多余数字, 故不用. */
	unsigned char buf[9];
	struct i2c_msg_k2 msg;
	struct i2c_rdwr_k2 data;
	int i;
	(void)fd;
	if (fd_i2c < 0)
		return;
	buf[0] = 0x10;
	for (i = 0; i < 8; i++)
		buf[1 + i] = (i < n) ? segs[i] : 0x00;
	msg.addr = 0x30; msg.flags = 0; msg.len = 9; msg.buf = buf;
	data.msgs = &msg; data.nmsgs = 1;
	ioctl(fd_i2c, I2C_RDWR, (unsigned long)&data);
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
	if (ip >= 10)
		s[n++] = SEG_DIG[ip / 10];
	s[n++] = SEG_DIG[ip % 10] | 0x80;
	s[n++] = SEG_DIG[fp];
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
		alarm = g_k2.alarm || g_plat_door_alarm || g_plat_fatigue;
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
			/* 课件时序：红100/灭50 红100/灭50 绿100/灭50 绿100/灭50
			 *           蓝100/灭50 蓝100/灭350（一周期 1050ms） */
			k2_led(fd_led, RED_LED, 1);    msleep(100);
			k2_led(fd_led, RED_LED, 0);    msleep(50);
			k2_led(fd_led, RED_LED, 1);    msleep(100);
			k2_led(fd_led, RED_LED, 0);    msleep(50);
			k2_led(fd_led, GREEN_LED, 1);  msleep(100);
			k2_led(fd_led, GREEN_LED, 0);  msleep(50);
			k2_led(fd_led, GREEN_LED, 1);  msleep(100);
			k2_led(fd_led, GREEN_LED, 0);  msleep(50);
			k2_led(fd_led, BLUE_LED, 1);   msleep(100);
			k2_led(fd_led, BLUE_LED, 0);   msleep(50);
			k2_led(fd_led, BLUE_LED, 1);   msleep(100);
			k2_led(fd_led, BLUE_LED, 0);   msleep(350);
			continue;
		}
		if (bad) {
			/* 无网络/GPS：红300/灭200 绿300/灭200 蓝300/灭200 */
			k2_led(fd_led, RED_LED, 1);    msleep(300);
			k2_led(fd_led, RED_LED, 0);    msleep(200);
			k2_led(fd_led, GREEN_LED, 1);  msleep(300);
			k2_led(fd_led, GREEN_LED, 0);  msleep(200);
			k2_led(fd_led, BLUE_LED, 1);   msleep(300);
			k2_led(fd_led, BLUE_LED, 0);   msleep(200);
			continue;
		}
		k2_led(fd_led, GREEN_LED, 1); msleep(200);
		k2_led(fd_led, GREEN_LED, 0); msleep(1000);
	}
	return NULL;
}

/* ---------------- display thread ---------------- */
/* 毫秒时基：自动轮播 4.5s/页 用，10s 无按键判定同样用它（无符号回绕安全） */
static unsigned long now_ms(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (unsigned long)tv.tv_sec * 1000UL + (unsigned long)tv.tv_usec / 1000UL;
}

#define PAGE_MAX 10
static const char *page_name[PAGE_MAX] = {
	"样品箱温度", "温度上限", "温度下限", "样品箱门", "风扇",
	"蜂鸣器", "报警状态", "GPS定位", "4G网络", "累计里程"
};

/* 蜂鸣器页 / 报警状态页 = 温度报警 或 箱门报警（g_k2 内状态） */
#define ALARM_STATE() (g_k2.temp_alarm || g_k2.door_alarm || g_plat_door_alarm || g_plat_fatigue)

static void page_value_str(int p, char *val, int valsz, char *disp, int dispsz)
{
	/* val=数值串, disp=8位显示串(最高两位页码+后6位数值右对齐) */
	k2_lock();
	switch (p) {
	case 0: snprintf(val, valsz, "%.1f", g_k2.temp); break;
	case 1: snprintf(val, valsz, "%.1f", g_temp_max); break;
	case 2: snprintf(val, valsz, "%.1f", g_temp_min); break;
	case 3: snprintf(val, valsz, "%d", g_k2.door_open); break;
	case 4: snprintf(val, valsz, "%d", g_k2.fan_on); break;
	case 5: snprintf(val, valsz, "%d", ALARM_STATE()); break;
	case 6: snprintf(val, valsz, "%d", ALARM_STATE()); break;
	case 7: snprintf(val, valsz, "%d", g_k2.gps_fix); break;
	case 8: snprintf(val, valsz, "%d", g_k2.net_ok); break;
	default: snprintf(val, valsz, "%.1f", g_mileage_km); break;
	}
	k2_unlock();
	snprintf(disp, dispsz, "%02d%6s", p + 1, val);
}

static void page_print(int p)
{
	char val[16], disp[16];
	page_value_str(p, val, sizeof(val), disp, sizeof(disp));
	printf("[数码管] 第%02d/%d页 %s:%s | 显示\"%s\"\n",
	       p + 1, PAGE_MAX, page_name[p], val, disp);
	fflush(stdout);
}

static void page_draw(int p)
{
	char val[16], disp[16];
	unsigned char segs[8];
	int i, pos;
	page_value_str(p, val, sizeof(val), disp, sizeof(disp));
	for (i = 0; i < 8; i++)
		segs[i] = 0x00;
	segs[0] = SEG_DIG[(p + 1) / 10];
	segs[1] = SEG_DIG[(p + 1) % 10];
	/* 数值右对齐填入后6位, 小数点并入前一位段码的bit7 */
	pos = 7;
	{
		int dot_pending = 0; /* 小数点属于它左边一位(尚未填入) */
		for (i = (int)strlen(val) - 1; i >= 0 && pos >= 2; i--) {
			if (val[i] == '.') {
				dot_pending = 1;
			} else if (val[i] >= '0' && val[i] <= '9') {
				segs[pos] = SEG_DIG[val[i] - '0'];
				if (dot_pending) { segs[pos] |= 0x80; dot_pending = 0; }
				pos--;
			} else if (val[i] == '-') {
				segs[pos--] = 0x40;
			}
		}
	}
	k2_seg_show(fd_zlg, segs, 8);
}

/* 按键码 = ZLG72128 驱动上报的 ev.code（key-zlg72128.c key_list_def）
 * 前翻(上一页): 0xf7 或 0x14；后翻(下一页): 0xfb 或 0x13；其余键忽略 */
#define KEY_PREV_A  0xf7
#define KEY_PREV_B  0x14
#define KEY_NEXT_A  0xfb
#define KEY_NEXT_B  0x13

static void *disp_thread(void *arg)
{
	struct input_event ev;
	int page = 0, manual = 0;
	unsigned long last_key = now_ms(), last_cycle = now_ms();
	(void)arg;
	page_draw(0); /* 启动即显示第01页, 之后3秒/页轮播 */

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
				int dir = 0;
				if (ev.code == KEY_PREV_A || ev.code == KEY_PREV_B)
					dir = -1;		/* 前翻 */
				else if (ev.code == KEY_NEXT_A || ev.code == KEY_NEXT_B)
					dir = 1;		/* 后翻 */
				/* 其他键忽略：不翻页、不回显、不影响轮播计时 */
				if (dir) {
					page = (page + dir + PAGE_MAX) % PAGE_MAX;
					manual = 1;
					last_key = now_ms();
					page_print(page);	/* 手动翻页：控制台回显 */
					page_draw(page);
					fflush(stdout);
				}
			}
		}

		if (manual && now_ms() - last_key >= 10000UL)	/* 10 秒无按键 */
			manual = 0;

		if (!manual && now_ms() - last_cycle >= 3000UL) {	/* 每页 4.5 秒 */
			last_cycle = now_ms();
			page = (page + 1) % PAGE_MAX;
			page_draw(page);	/* 自动轮播：不回显 */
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
	if (fd_motor < 0)
		return;
	if (on) {
		ioctl(fd_motor, DC_MOTOR_RATE, &rate);
		ioctl(fd_motor, DC_MOTOR_ON);
		printf("[风扇] ON rate=0x%x\n", rate);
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
			if (!alarm && g_plat_fan == 0) { k2_lock(); g_plat_fan = -1; k2_unlock(); }
			if (((alarm && g_plat_fan != 0) || g_plat_fan == 1) && !fan) {
				fan_set(1);
				k2_lock(); g_k2.fan_on = 1; k2_unlock();
				printf("[温度] %.1f C 越界，风扇开\n", t);
			} else if (((t <= tmax && t >= tmin && g_plat_fan != 1) || g_plat_fan == 0) && fan) {
				fan_set(0);
				k2_lock(); g_k2.fan_on = 0; k2_unlock();
				printf("[温度] %.1f C 回落，风扇关\n", t);
			}
			k2_lock();
			g_k2.temp_alarm = alarm;
			g_k2.alarm = alarm || g_k2.door_alarm;
			k2_unlock();
			if (alarm) {
				static int alarm_tick = 0;
				if (alarm_tick++ % 8 == 0)
					printf("[温度] %.1f C 越界报警!\n", t);
			}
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
					k2_unlock();
					printf("[光电] raw=%d -> 门%s\n", v, v ? "关闭" : "打开");
					fflush(stdout);
					last = v;
				}
				/* 每10次(~1s)打印一次原始值，确认电平是否变化 */
				tick++;
				if (tick >= 150) {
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
			if (!door) {
				int was;
				k2_lock();
				was = g_k2.door_alarm || g_plat_door_alarm;
				g_k2.door_alarm = 0;
				g_plat_door_alarm = 0;
				g_k2.alarm = g_k2.temp_alarm;
				k2_unlock();
				if (was) {
					printf("[箱门] 已关闭，报警解除\n");
					fflush(stdout);
				}
			}
			last_state = door;
			open_sec = 0;
		} else if (door == 0) {
			/* 关闭状态约每7.5秒报一次心跳(串口慢1.5倍) */
			static int hb = 0;
			hb++;
			if (hb >= 8) {
				hb = 0;
				printf("[箱门] 光电开关: 关闭 (运行中)\n");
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
					g_k2.alarm = 1;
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
		alarm = g_k2.temp_alarm || g_k2.door_alarm || g_plat_door_alarm || g_plat_fatigue;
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
	time_t last_report = 0, last_at = 0, last_hb = 0;
	unsigned long last_print_ms = 0;
	double prev_lat = 0, prev_lon = 0;
	time_t last_mile = 0;
	/* 默认最后位置=河北地质大学, GPS未定位时也上报, 平台数据/告警保持更新 */
	double last_lat = 3807.4592, last_lon = 11440.1486, last_t = 0;
	long last_date = 0;
	time_t last_fix_at = 0;
	int have_fix = 0, prev_state = -1;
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
		Heartbeat_Frame_Report();
		net_recv_dump(500);
		last_hb = time(NULL);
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

		k2_lock();
		g_k2.gps_fix = fix;
		k2_unlock();

		now = time(NULL);
		if (fix && now_ms() - last_print_ms >= 7500UL) {
			last_print_ms = now_ms();
			printf("[GPS] fix UTC %02d:%02d:%02d lat=%.6f lon=%.6f\n",
			       (int)t / 10000, ((int)t / 100) % 100, (int)t % 100,
			       (double)(long)(lat / 100.0) + (lat - (double)(long)(lat / 100.0) * 100.0) / 60.0,
			       (double)(long)(lon / 100.0) + (lon - (double)(long)(lon / 100.0) * 100.0) / 60.0);
		}

		if (fix && now - last_mile >= 5) {
			double dla = (double)(long)(lat / 100.0) + (lat - (double)(long)(lat / 100.0) * 100.0) / 60.0;
			double dlo = (double)(long)(lon / 100.0) + (lon - (double)(long)(lon / 100.0) * 100.0) / 60.0;
			if (prev_lat != 0 && prev_lon != 0) {
				long dx = (long)((dlo - prev_lon) * 87000.0);
				long dy = (long)((dla - prev_lat) * 111000.0);
				long long d2 = (long long)dx * dx + (long long)dy * dy;
				long dist = 0, bit;
				for (bit = 1LL << 30; bit > 0; bit >>= 2) {
					if (d2 >= dist + bit) { d2 -= dist + bit; dist = (dist >> 1) + bit; }
					else dist >>= 1;
				}
				if (dist >= 10 && dist <= 5000) {
					k2_lock(); g_mileage_km += dist / 1000.0; k2_unlock();
				}
			}
			prev_lat = dla; prev_lon = dlo; last_mile = now;
		}
		if (now - last_hb >= 30) {
			last_hb = now;
			if (Heartbeat_Frame_Report() == 1) {
				k2_lock(); g_k2.net_ok = 1; k2_unlock();
			}
			net_recv_dump(500);
		}
		if (date != 0) {
			/* RMC即使未定位(V)也带UTC日期时间, 用它保证上报时间新鲜 */
			last_date = date; last_t = t; last_fix_at = now; have_fix = 1;
			if (fix && lat != 0 && lon != 0) {
				last_lat = lat; last_lon = lon;
			}
		}
		{
			/* 状态变化(报警/门/风扇)立即上报, 平台告警实时刷新 */
			int cur_state;
			k2_lock();
			cur_state = (g_k2.temp_alarm ? 1 : 0) | (g_k2.door_alarm ? 2 : 0) |
			            (g_k2.door_open ? 4 : 0) | (g_k2.fan_on ? 8 : 0) |
			            (g_plat_door_alarm ? 16 : 0);
			k2_unlock();
			if (prev_state >= 0 && cur_state != prev_state && have_fix)
				last_report = 0;
			prev_state = cur_state;
		}
		if (have_fix && now - last_report >= REPORT_SEC) {
			double rt = last_t;
			last_report = now;
			if (!fix) {
				/* GPS暂时无信号: 用最后位置+递增时间继续上报, 告警/温度保持更新 */
				long sec = (long)last_t % 100 + (long)(now - last_fix_at);
				long hh = (long)last_t / 10000, mm = ((long)last_t / 100) % 100;
				mm += sec / 60; sec %= 60; hh = (hh + mm / 60) % 24; mm %= 60;
				rt = hh * 10000 + mm * 100 + sec;
			}
			ret = Position_Frame_Report(last_lat, last_lon, last_date, rt);
			printf("[RPT] 0x0200 ret=%d\n", ret);
			if (ret == 1) {
				k2_lock(); g_k2.net_ok = 1; k2_unlock();
			} else {
				k2_lock(); g_k2.net_ok = 0; k2_unlock();
			}
			net_recv_dump(500);
		}

		if (!fix && now - last_at >= 10) {
			last_at = now;
			write(atfd, "AT+QGPS=1\r", 10);
		}
 		net_recv_dump(0); /* 轮询平台下行 0x8811/8812/8819 等 */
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
	printf("  tempmax <上限>        设置温度上限(℃), 范围0~60且需大于下限, 如: tempmax 28.5\n");
	printf("                        只输入 tempmax 则显示当前阈值(下限~上限)\n");
	printf("  uppath [坐标文件名]  上传历史路径数据, 不带参数默认 path01.txt\n");
	printf("    格式1 纬度,经度[,日期ddmmyy,时间hhmmss]  例: 30.526356,114.361693\n");
	printf("    格式2 日期 时间 经度 纬度 [高程...]      例: 261222 093000 114.5448420 38.02409100\n");
	printf("           日期 YYMMDD 或 YYYYMMDD, 时间 HHMMSS 均为北京时间, 程序自动转 UTC 上报\n");
	printf("    格式3 CSV 日期,时间,经度,纬度,...        例: 2026-12-28,11:00:00,114.516638,38.041671\n");
	printf("           表头行自动跳过, 时间为北京时间\n");
	printf("  示例: uppath path01.txt / uppath path_sample.txt / uppath track_museum.txt\n");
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
	printf("累计里程  : %.1f km\n", g_mileage_km);
	k2_unlock();
}

static double dec_to_ddmm(double dec)
{
	int deg = (int)dec;
	double min = (dec - deg) * 60.0;
	return deg * 100 + min;
}

/* 月天数（含闰年） */
static int mdays(int y, int m)
{
	if (m == 2)
		return (((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0)) ? 29 : 28;
	return (m == 4 || m == 6 || m == 9 || m == 11) ? 30 : 31;
}

/* 北京时间 -> UTC：回退 8 小时，处理跨日/跨月/跨年（就地修改） */
static void bj_to_utc(int *y, int *m, int *d, int *hh, int *mi, int *ss)
{
	*hh -= 8;
	if (*hh < 0) {
		*hh += 24;
		(*d)--;
		if (*d < 1) {
			(*m)--;
			if (*m < 1) {
				*m = 12;
				(*y)--;
			}
			(*d) = mdays(*y, *m);
		}
	}
}

/* 日期 token：YYMMDD(6) 或 YYYYMMDD(8) -> 年月日 */
static int parse_date_tok(const char *s, int *y, int *m, int *d)
{
	int len, v;
	if (s == NULL || *s == '\0')
		return -1;
	len = (int)strlen(s);
	if (len != 6 && len != 8)
		return -1;
	v = atoi(s);
	if (v <= 0)
		return -1;
	*y = (len == 8) ? v / 10000 : 2000 + v / 10000;
	*m = (v / 100) % 100;
	*d = v % 100;
	if (*m < 1 || *m > 12 || *d < 1 || *d > 31)
		return -1;
	return 0;
}

/* 时间 token：HHMMSS(6) -> 时分秒（北京时间） */
static int parse_time_tok(const char *s, int *hh, int *mi, int *ss)
{
	int v;
	if (s == NULL || strlen(s) != 6)
		return -1;
	v = atoi(s);
	*hh = v / 10000;
	*mi = (v / 100) % 100;
	*ss = v % 100;
	if (*hh > 23 || *mi > 59 || *ss > 59)
		return -1;
	return 0;
}

static void cmd_uppath(const char *fname)
{
	FILE *fp;
	char line[512];
	char fpath[512];
	int cnt = 0;

	if (fname == NULL || *fname == '\0')
		fname = "path01.txt";	/* 无参数默认轨迹文件 */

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
		long date = 0;
		int y = 0, mo = 0, d = 0, hh = 0, mi = 0, ss = 0;
		int have_dt = 0, bj = 0;
		int n;
		char *p = line;
		char ds[32], ts[32];

		while (*p == ' ' || *p == '\t') p++;
		if (*p == '#' || *p == '\n' || *p == '\r' || *p == '\0')
			continue;

		/* ① CSV：日期,时间,经度,纬度[,高程...]（track_sample.csv，表头自动跳过） */
		if (sscanf(p, "%d-%d-%d,%d:%d:%d,%lf,%lf",
			   &y, &mo, &d, &hh, &mi, &ss, &dlo, &dla) == 8 &&
		    y > 1900 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31) {
			have_dt = 1;
			bj = 1;
		}
		/* ② 现有格式：纬度,经度[,日期ddmmyy,时间hhmmss]（十进制度，时间已是UTC） */
		else if ((n = sscanf(p, "%lf,%lf,%lf,%lf", &dla, &dlo, &dd, &tt)) >= 2) {
			if (n >= 4) {
				date = (long)dd;
				have_dt = 1;
			}
		}
		/* ③ 轨迹文本：日期 时间 经度 纬度 [高程...]（北京时间） */
		else if (sscanf(p, "%31s %31s %lf %lf", ds, ts, &dlo, &dla) == 4) {
			if (parse_date_tok(ds, &y, &mo, &d) != 0 ||
			    parse_time_tok(ts, &hh, &mi, &ss) != 0)
				continue;	/* 日期/时间不合法，跳过该行 */
			have_dt = 1;
			bj = 1;
		} else
			continue;		/* 无法识别的行，跳过 */

		if (!have_dt) {
			/* ②未带日期时间：取当前 UTC 日期时间 */
			time_t now = time(NULL);
			struct tm *u = gmtime(&now);
			date = (long)(u->tm_mday) * 10000 + (long)(u->tm_mon + 1) * 100 +
			       (long)(u->tm_year % 100);
			tt = (double)(u->tm_hour) * 10000 + (double)(u->tm_min) * 100 +
			     (double)(u->tm_sec);
		} else if (bj) {
			/* ①③ 北京时间 -> UTC，组 0x0200 需要的 ddmmyy / hhmmss */
			bj_to_utc(&y, &mo, &d, &hh, &mi, &ss);
			date = (long)d * 10000 + (long)mo * 100 + (long)(y % 100);
			tt = (double)hh * 10000 + (double)mi * 100 + (double)ss;
		}

		Position_Frame_Report(dec_to_ddmm(dla), dec_to_ddmm(dlo), date, tt);
		cnt++;
		printf("[uppath] %d: (%.6f, %.6f) date=%06ld time=%06ld\n",
		       cnt, dla, dlo, date, (long)tt);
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
		if (fgets(buf, sizeof(buf), stdin) == NULL) {
			sleep(1); /* stdin关闭/EOF时保持程序运行, 不退出 */
			continue;
		}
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
		else if (!strncmp(buf, "tempmax", 7) &&
		         (buf[7] == '\0' || buf[7] == ' ' || buf[7] == '\t')) {
			float v, vmin, vmax;
			const char *p = buf + 7;
			while (*p == ' ' || *p == '\t') p++;
			k2_lock();
			vmin = g_temp_min;
			vmax = g_temp_max;
			k2_unlock();
			if (*p == '\0') {
				printf("[阈值] 当前温度阈值: %.1f ~ %.1f C\n", vmin, vmax);
			} else if (sscanf(p, "%f", &v) == 1 &&
			           v >= 0.0f && v <= 60.0f && v > vmin) {
				k2_lock();
				g_temp_max = v;
				vmax = g_temp_max;
				k2_unlock();
				printf("[阈值] 温度上限改为: %.1f C (当前范围 %.1f ~ %.1f C)\n",
				       vmax, vmin, vmax);
			} else {
				printf("用法: tempmax <0~60> 且需大于当前下限 %.1f C  例: tempmax 28.5\n",
				       vmin);
			}
		}
		else if (!strncmp(buf, "uppath", 6) &&
		         (buf[6] == '\0' || buf[6] == ' ' || buf[6] == '\t')) {
			char *p = buf + 6;
			while (*p == ' ' || *p == '\t') p++;
			cmd_uppath(p);	/* 无参数 -> 默认 path01.txt */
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
	printk_restore();
	if (fd_pwm >= 0) {
		/* 退出静音：与 k2_beep(0) 同一静音序列，停在起始高电平 */
		pwm_silence(fd_pwm);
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

int main(void)
{
	pthread_t tid;
	int pre = 255, div;

	signal(SIGINT, on_exit_sig);
	signal(SIGTERM, on_exit_sig);
	signal(SIGPIPE, SIG_IGN); /* 平台断开时send不杀进程 */
	signal(SIGHUP, SIG_IGN);  /* 串口断开继续运行 */

	printk_quiet();
	printf("地质样品运输监控终端 (课题2) 启动\n");
	printf("[阈值] 当前温度阈值: %.1f ~ %.1f C\n", g_temp_min, g_temp_max);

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
		/* 33 -> 128：驱动 SET_PRE 为空操作(实际预分频1/分频1/4)，
		 * 旧值 33 时 TCNT=1056 实测约 7.8kHz 听不见；128 -> TCNT=4096 约 2kHz */
		div = 128;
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

	cmd_thread(NULL);
	printk_restore();
	return 0;
}
