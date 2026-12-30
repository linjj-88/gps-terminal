#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>

#include "adc_driver.h"

int main(int argc, const char *argv[])
{
	int fd;
	int data;
	char ch;

	printf("*******************************\n");
	printf("please change Sensor type:\n");
	printf("A: alcohol sensor(switch AD1)\n");
	printf("L: light sensor(switch AD2)\n");
	printf("S: smoke sensor(switch AD4)\n");
	printf("F: flame sensor(switch AD3)\n");
	printf("P: potentiometer(no switch)\n");
	printf("*******************************\n");

	fprintf(stderr, "input type:");

	fd = open("/dev/adc", O_RDWR);
	if (fd < 0) {
		perror("open");
		exit(1);
	}

	ch = getchar();

	switch(ch) {
	case 'A':
		ioctl(fd, SET_CHANNEL, ALCOHOL_CHANNEL);
		break;
	case 'L':
		ioctl(fd, SET_CHANNEL, LIGHT_CHANNEL);
		break;
	case 'S':
		ioctl(fd, SET_CHANNEL, SMOKE_CHANNEL);
		break;
	case  'F':
		ioctl(fd, SET_CHANNEL, FLAME_CHANNEL);
		break;
	case  'P':
		ioctl(fd, SET_CHANNEL, POTENTIOMETER);
		break;
	default:
		break;
	}

	while(1) {
		read(fd, &data, sizeof(data));
		printf("Vol: %0.2fV\n", 1.8 * data / 4096);
		usleep(1000000);
	}


	return 0;
}
