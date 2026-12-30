#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/ioctl.h>


/*
 *IOCTL CMD
 *_IOWR(type, nr, size)
 * */
#define IOCTL_MAGIC 	'S'
#define ROTATE_0 	_IO(IOCTL_MAGIC, 0) 
#define ROTATE_45 	_IO(IOCTL_MAGIC, 1) 
#define ROTATE_90 	_IO(IOCTL_MAGIC, 2) 
#define ROTATE_135 	_IO(IOCTL_MAGIC, 3) 
#define ROTATE_180 	_IO(IOCTL_MAGIC, 4) 
#define SET_ANGLE	_IO(IOCTL_MAGIC, 5)

#define LINES 4

char *brief[LINES] = {
	"-----------------------------",
	"|        servo test         |",
	"|     please switch D6      |",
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
	int fd;
	int angle = 1;

	fd = open("/dev/servo", O_RDWR);
	if (fd < 0) {
		perror("open");
		exit(1);
	}

	draw_string(brief, LINES);
	while(1)
	{
#if 1
		printf("Please input angle:");
		scanf("%d", &angle);
		getchar();

		if (angle >= 0 && angle <= 180) {
			ioctl(fd, SET_ANGLE, angle);
			printf("rotate angle: %d\n", angle);
		}
		else
			printf("invaled value, value range is 0 ~ 180\n");
#endif
#if 0
		ioctl(fd, ROTATE_0);
		sleep(5);
		ioctl(fd, ROTATE_45);
		sleep(5);
		ioctl(fd, ROTATE_90);
		sleep(5);
		ioctl(fd, ROTATE_135);
		sleep(5);
		ioctl(fd, ROTATE_180);
		sleep(5);
#endif
	}

	return 0;
}
