#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>

#define PWM_MAGIC 'K'
#define PWM_ON  _IO(PWM_MAGIC, 0)
#define PWM_OFF _IO(PWM_MAGIC, 1)
#define SET_PRE _IOW(PWM_MAGIC, 2, int)
#define SET_CNT _IOW(PWM_MAGIC, 3, int)

int main(int argc, char **argv)
{
	int fd, pre = 255, div, i;
	int freq = 2000;
	int loops = 5;

	if (argc > 1)
		freq = atoi(argv[1]);
	if (argc > 2)
		loops = atoi(argv[2]);

	fd = open("/dev/pwm", O_RDWR);
	if (fd < 0) {
		perror("open /dev/pwm");
		return 1;
	}
	printf("fd=%d freq=%d loops=%d\n", fd, freq, loops);

	ioctl(fd, SET_PRE, &pre);
	div = (0x4200000 / 256 / 4) / freq;
	printf("div=%d\n", div);
	ioctl(fd, SET_CNT, &div);

	for (i = 0; i < loops; i++) {
		printf("[%d] PWM_ON\n", i);
		ioctl(fd, PWM_ON);
		sleep(1);
		printf("[%d] PWM_OFF\n", i);
		ioctl(fd, PWM_OFF);
		sleep(1);
	}

	/* 持续响5秒供示波器/耳朵确认 */
	printf("continuous ON 5s...\n");
	ioctl(fd, SET_CNT, &div);
	ioctl(fd, PWM_ON);
	sleep(5);
	ioctl(fd, PWM_OFF);
	printf("done\n");
	close(fd);
	return 0;
}
