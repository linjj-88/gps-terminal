#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <string.h>
#include <poll.h>
#include <linux/input.h>
#include "zlg72128.h"

//#define INPUT_DEV	 "/dev/input/event0"
#define INPUT_DEV	 "/dev/input/event4"
#define LED_DEV	     "/dev/zlg72128-0"

int main(int argc,char *argv[])
{
	int fd,fd_led;
	struct input_event key;

	fd = open(INPUT_DEV,O_RDONLY);
	if(fd < 0)
	{
		perror("open dev");
		return 1;
	}

	fd_led = open(LED_DEV,O_RDONLY);
	if(fd_led < 0)
	{
		perror("open dev");
		return 1;
	}
	printf("---------fd_led init--------- \n");
	while(1)
	{
		read(fd,&key,sizeof(key));
		
			if(key.value == 0 || key.value == 1){
				printf("key %d %s\n",key.code,(key.value)?"Press":"Release");
			}
		
		if(key.type == EV_KEY){
			if(key.value == 1 )
			{
				printf("-----------value = %d  %#x --------------\n",key.code,key.code);
				switch(key.code)
				{
				case 0x03:
					 ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x3f);
					break;
				case 0xf7:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x06);
					break;
				case 0xfb:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x5b);
					break;
				case 0xfd:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x4f);
					break;
				case 0x14:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x66);
					break;
				case 0x13:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x6d);
					break;
				case 0x12:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x7d);
					break;
				case 0x0c:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x07);
					break;
				case 0x0b:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x7f);
					break;
				case 0x0a:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x6f);
					break;
				case 0xfe:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x77);
					break;
				case 0x11:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x7c);
					break;
				case 0x09:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x39);
					break;
				case 0x1d:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x5e);
					break;
				case 0x1:
					ioctl(fd_led,ZLG72128_DIGITRON_DISP_NUM, 0x5e);
					break;
				case 0x02://#
					goto exit;
				case 0x04://*
					printf("ok!!!!! \n");
					break;
				}
			}
		}
	}
exit:
	close(fd);
	return 0;
}
