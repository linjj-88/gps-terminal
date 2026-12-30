#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/ioctl.h>

//#include "fs4418_gpio.h"

int main(int argc, char **argv)
{
	int fd;
	int data;

	fd = open("/dev/infrared", O_RDWR);
	if (fd < 0) {
		perror("open");
		exit(1);
	}

	while(1)
	{
		read(fd, &data, sizeof(data));
		printf("infrared sensor detected: %s\n", data == 1 ? "Somebody":"Nobody");
		
	}

	return 0;
}
