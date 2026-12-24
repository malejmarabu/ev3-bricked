// Connects a serial port to the Bluetooth stack with the H4 protocol.
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#define N_HCI 15
#define HCIUARTSETPROTO _IOW('U', 200, int)

int main(int argc, char **argv)
{
	struct termios t;
	int ldisc = N_HCI, fd = argc > 1 ? open(argv[1], O_RDWR | O_NOCTTY) : -1;

	if (fd < 0 || tcgetattr(fd, &t) < 0) {
		perror("hciattach");
		return 1;
	}
	cfmakeraw(&t);
	t.c_cflag |= CLOCAL | CREAD;
	cfsetspeed(&t, B460800);
	tcsetattr(fd, TCSANOW, &t);
	tcflush(fd, TCIOFLUSH);
	if (ioctl(fd, TIOCSETD, &ldisc) < 0 || ioctl(fd, HCIUARTSETPROTO, 0) < 0) {
		perror("hciattach");
		return 1;
	}
	for (;;)
		pause();
}
