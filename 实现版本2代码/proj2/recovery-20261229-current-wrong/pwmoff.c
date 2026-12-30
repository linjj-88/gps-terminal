#include <fcntl.h>
#include <sys/ioctl.h>
int main(void)
{
	int fd = open("/dev/pwm", 2);
	if (fd < 0)
		return 1;
	ioctl(fd, _IO('K', 1));
	close(fd);
	return 0;
}
