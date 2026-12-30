#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/ioctl.h>

#define LINES 4

char *brief[LINES] = {
	"-----------------------------",
	"|     light_elec test       |",
	"|    please switch D14      |",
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
	int i = 0;
	int buf;
	int state_old;
	draw_string(brief, LINES);
	fd = open("/dev/light_E", O_RDWR);
	if (fd < 0) {
		perror("open");
		exit(1);
	}
	while(1)
	{
		read(fd, &buf, sizeof(int));
		printf("current state %s\n", buf == 1 ? "shade":"no shade");
	}

	return 0;
}
