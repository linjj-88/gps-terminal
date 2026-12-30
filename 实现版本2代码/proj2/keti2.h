#ifndef KETI2_H
#define KETI2_H

#include <pthread.h>

#define DEV_LED      "/dev/led"
#define DEV_ZLG      "/dev/zlg72128-0"
#define DEV_KEY      "/dev/input/event4"
#define DEV_I2C      "/dev/i2c-2"
#define DEV_MOTOR    "/dev/dc_motor"
#define DEV_IR       "/dev/light_E"
#define DEV_PWM      "/dev/pwm"

#define DOOR_TIMEOUT 30

extern float g_temp_min, g_temp_max;
extern double g_mileage_km;
extern int g_plat_door_alarm; /* 0x8811 */
extern int g_plat_fan;        /* 0x8812: -1未下发 0关 1开 */
extern int g_plat_fatigue;    /* 0x8818: 0解除 1疲劳 2超时 */

typedef struct {
	float temp;
	int temp_alarm;
	int door_open;
	int door_alarm;
	int fan_on;
	int gps_fix;
	int net_ok;
	int alarm;
	int boot_done;
} k2_state_t;

extern k2_state_t g_k2;
extern pthread_mutex_t g_lock;

void k2_lock(void);
void k2_unlock(void);

void k2_led(int fd, char color, int on);
void k2_beep(int fd, int on);
void k2_seg_show(int fd, const unsigned char *segs, int n);

#endif
