#include <errno.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/ioctl.h>

/*
 *IOCTL CMD
 *_IOWR(type, nr, size)
 * */

#define IOCTL_MAGIC 	'D'
#define DC_MOTOR_ON 	_IO(IOCTL_MAGIC, 0) 
#define DC_MOTOR_OFF 	_IO(IOCTL_MAGIC, 1) 
#define DC_MOTOR_DIR	_IOW(IOCTL_MAGIC, 2, int)	
#define DC_MOTOR_RATE	_IOW(IOCTL_MAGIC, 3, int)

#define LINES 4

char *brief[LINES] = {
	"-----------------------------",
	"|      dc_motor test        |",
	"|  please switch D12D13     |",
	"-----------------------------",
};

void draw_string(char *buf[], unsigned int line)
{
	int i;
	for (i = 0; i < line; i++)
		printf("%s\n", buf[i]);
}

int main(int argc, char **argv)
{
	int ret;
	int fd;
	int i = 0;
	draw_string(brief, LINES);
	fd = open("/dev/dc_motor", O_RDWR);
	if (fd < 0) {
		perror("open");
		exit(1);
	}

	while(1)
	{
		printf("input your operation: 0:reverse, 1:foreward, 2:stop, 3:rate\n");
		scanf("%d", &i);
		getchar();

		switch(i) {
		case 0:
			ioctl(fd, DC_MOTOR_ON);
			ioctl(fd, DC_MOTOR_DIR, &i);
			printf("reverse\n");
			break;

		case 1:
			ioctl(fd, DC_MOTOR_ON);
			ioctl(fd, DC_MOTOR_DIR, &i);
			printf("foreward\n");
			break;
		case 2:
			ioctl(fd, DC_MOTOR_OFF);
			printf("stop\n");
			break;
		case 3:
			printf("input rate:(forward(0-255), reverse(255-0)\n");
			scanf("%d", &i);
			ret = ioctl(fd, DC_MOTOR_RATE, &i);
			if (ret < 0) {
				printf("ioctl err:%d, errno:%d, strerror(errno):%s.\n", ret, errno, strerror(errno));
				break;
			}
			printf("set rate:%i\n", i);
			break;
		}
	}

	return 0;
}
