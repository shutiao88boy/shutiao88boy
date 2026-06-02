
/*
 * Empty C++ Application
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <termios.h>
#include <signal.h>
#include <linux/rtc.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/vfs.h>
#include <termios.h>
#include <stdint.h>
#include <poll.h>

#include <thread>
#include <string>
#include <vector>
#include <iostream>

void print_serial_config(int fd)
{
    struct termios tty;
    if (tcgetattr(fd, &tty) != 0)
    {
        perror("tcgetattr");
        return;
    }

    // 波特率
    speed_t ispeed = cfgetispeed(&tty);
    speed_t ospeed = cfgetospeed(&tty);
    printf("Input speed : %d\n", ispeed);
    printf("Output speed: %d\n", ospeed);

    // 数据位
    printf("Data bits   : ");
    switch (tty.c_cflag & CSIZE) {
        case CS5: printf("5\n"); break;
        case CS6: printf("6\n"); break;
        case CS7: printf("7\n"); break;
        case CS8: printf("8\n"); break;
    }

    // 校验位
    printf("Parity      : ");
    if (tty.c_cflag & PARENB) {
        if (tty.c_cflag & PARODD) printf("Odd\n");
        else printf("Even\n");
    } else {
        printf("None\n");
    }

    // 停止位
    printf("Stop bits   : ");
    if (tty.c_cflag & CSTOPB) printf("2\n");
    else printf("1\n");

    // 硬件流控
    printf("HW FlowCtrl : %s\n",
           (tty.c_cflag & CRTSCTS) ? "Enabled" : "Disabled");

    // 软件流控
    printf("SW FlowCtrl : %s\n",
           (tty.c_iflag & (IXON | IXOFF | IXANY)) ? "Enabled" : "Disabled");

    // 原始模式检查
    printf("ICANON      : %s\n",
           (tty.c_lflag & ICANON) ? "Enabled(Line mode)" : "Disabled(Raw mode)");

    printf("Echo        : %s\n",
           (tty.c_lflag & ECHO) ? "On" : "Off");

    printf("Processed I/O: %s\n",
           (tty.c_lflag & ISIG) ? "Signals" : "Raw bytes");
}

int hex2binary(const char *hex, int hexLen, char *buf, int bufLen)
{
	uint8_t *p = (uint8_t *)hex;
	uint8_t *s = (uint8_t *)buf;

	for(int i = 0; i < hexLen; i += 2) {
		uint8_t h = p[i + 0];
		uint8_t l = p[i + 1];
		if(h >= '0' && h <= '9')
			h -= '0';
		else if(h >= 'a' && h <= 'f')
			h = h - 'a' + 10;
		else if(h >= 'A' && h <= 'F')
			h = h - 'A' + 10;
		else
			break;

		if(l >= '0' && l <= '9')
			l -= '0';
		else if(l >= 'a' && l <= 'f')
			l = l - 'a' + 10;
		else if(l >= 'A' && l <= 'F')
			l = l - 'A' + 10;
		else
			break;

		s[0] = (h << 4) | l;
		s++;
	}
	return (char *)s - buf;
}

int binary2hex(const uint8_t *binary, int bLen, uint8_t *buf, int bufLen)
{
	if(bLen * 2 > bufLen) return - 1;

	uint8_t *s = (uint8_t *)buf;

	char hex[] = {
		'0','1','2','3',
		'4','5','6','7',
		'8','9','a','b',
		'c','d','e','f',
	};
	for (int i = 0; i < bLen; ++i) {
		uint8_t v = binary[i];
		uint8_t h = (v & 0xf0) >> 4;
		uint8_t l = v & 0x0f;

		s[2 * i] = hex[h];
		s[2 * i + 1] = hex[l];
	}
	return bLen * 2;
}

void readStatus(int *fd)
{
	printf("fd = %d\n", fd[0]);
	uint8_t buf[1024];

	uint8_t cbuf[64];
	while(fd[0]) {
		struct pollfd fds;
		fds.fd = fd[0];
		fds.events = POLLIN;
		int ret = poll(&fds, 1, 5000);
//		printf("fd = %d...\n", fd[0]);
		if(ret <= 0 ) {
			continue;
		}

		if(!(fds.revents & POLLIN)) {
			continue;
		}


		int bytes = read(fd[0], buf, 1024);
		binary2hex(buf, bytes, cbuf, 2 * bytes);
		cbuf[bytes * 2] = '\0';

		for(int i = 0; i < bytes; ++i) {
			printf("%.2x ", cbuf[i]);
		}
		printf("\n");
	}

}

void sendDb(int fd, int db)
{
	setValueToGpio(1);
	int val = db * 2;
	uint8_t v = (uint8_t)(val);
	uint8_t cmd[9] = {
			0x7e,
			0x7e,
			0x1f,
			0x01,
			0x02,
			v,
			0x00,
			0x0a,
			0x0d
	};

	write(fd, (const char *)cmd, 9);
	setValueToGpio(0);
}

int main()
{
	int fd = open("/dev/ttyUL2", O_RDWR | O_NOCTTY);
	if(fd == -1) {
		perror("open tty failed");
	} else {
		printf("open tty sucess\n");
	}

	print_serial_config(fd);

	struct termios tty;
	tcgetattr(fd, &tty);

	cfmakeraw(&tty);
	tty.c_cflag |= (CLOCAL | CREAD);
	tty.c_cflag &= ~CRTSCTS;

	tty.c_cc[VMIN] = 14;
	tty.c_cc[VTIME] = 2;
	tcsetattr(fd, TCSANOW, &tty);
	print_serial_config(fd);

	auto th = std::thread([&](){
		readStatus(&fd);
	});

	while(1) {
		std::string inst;
		std::cin >> inst;

		std::cout << "inst = " << inst << std::endl;
		if(inst == "quit") {
			break;
		} else if(inst == "status") {
			uint8_t cmd[8] = {
					0x7e,
					0x7e,
					0x1f,
					0xff,

					0x00,
					0x0a,
					0x0d
			};
			write(fd, (char *)cmd, 7);
			continue;
		} else if(inst == "gpio") {
			destroyGpio();
			std::cout << "<< " << std::endl;
			std::cin >> inst;
			g_gpio = std::atoi(inst.c_str());
			initGpio();
		}

		int db = std::stoi(inst);
		sendDb(fd, db);
	}

	close(fd);
	destroyGpio();
	fd = 0;

	th.join();
	printf("exit\n");
	return 0;
}
