/*
 * 串口通信程序 - Jetson Orin Nano与电脑端双向文本通信
 * 
 * 功能概述：
 * 本程序实现Jetson Orin Nano开发板与电脑之间的串口通信功能，
 * 支持双向文本信息传输。主要包括串口初始化、数据发送、数据接收
 * 三大核心功能，并提供完善的错误处理机制。
 * 
 * 硬件适配：
 * - 默认串口设备：/dev/ttyTHS1（Jetson Orin Nano专用高速串口）
 * - 支持通过修改SERIAL_PORT宏切换其他串口设备
 * 
 * 通信参数：
 * - 波特率：115200 bps
 * - 数据位：8位
 * - 停止位：1位
 * - 校验位：无
 * - 流控制：无
 * 
 * 使用方式：
 * 1. 编译：gcc main.c -o serial_comm -lpthread
 * 2. 运行：./serial_comm
 * 3. 输入消息并回车发送，输入"quit"退出程序
 * 
 * 注意事项：
 * - 需要root权限或正确的串口设备访问权限
 * - 确保串口设备路径正确
 * - 建议使用USB-TTL转换器连接电脑
 */

#include <stdio.h>          // 标准输入输出库
#include <stdlib.h>         // 标准库函数（exit等）
#include <string.h>         // 字符串处理函数
#include <unistd.h>         // Unix标准函数（read, write, close等）
#include <errno.h>          // 错误码定义
#include <termios.h>        // 终端属性控制（串口配置核心头文件）
#include <fcntl.h>          // 文件控制函数（open等）
#include <pthread.h>        // POSIX线程库
#include <signal.h>         // 信号处理
#include <poll.h>           // poll()函数支持
#include <stdint.h>         // 整数类型定义

/* 串口通信配置参数宏定义 */
#define SERIAL_PORT     "/dev/ttyTHS1"   // Jetson Orin Nano默认高速串口
#define BAUD_RATE       B115200          // 波特率：115200
#define BUFFER_SIZE     1024             // 数据缓冲区大小

/* 全局变量声明 */
static int serial_fd = -1;               // 串口文件描述符，-1表示未打开
static volatile int running = 1;         // 程序运行标志，volatile确保多线程可见性

/**
 * @brief 信号处理函数 - 捕获SIGINT信号（Ctrl+C）
 * 
 * @param sig 信号编号
 * @note 当用户按下Ctrl+C时，设置running标志为0，触发程序优雅退出
 */
void handle_signal(int sig) {
    running = 0;  // 设置退出标志，主线程和接收线程会检测到此标志并退出
}

/**
 * @brief 串口初始化函数
 * 
 * @param port 串口设备路径（如"/dev/ttyTHS1"）
 * @param baud_rate 波特率常量（如B115200）
 * @return 成功返回串口文件描述符，失败返回-1
 * 
 * @details 配置串口参数：8数据位、1停止位、无校验、无流控
 *          使用原始模式(raw mode)进行二进制数据传输
 */
int serial_init(const char *port, speed_t baud_rate) {
    // 打开串口设备
    // O_RDWR: 读写模式
    // O_NOCTTY: 不将串口设为控制终端
    // O_NDELAY: 非阻塞模式
    int fd = open(port, O_RDWR | O_NOCTTY);
    if (fd == -1) {
        perror("Failed to open serial port");
        return -1;
    }

    struct termios tty;                  // 终端属性结构体
    memset(&tty, 0, sizeof(tty));        // 初始化结构体为0

    // 获取当前终端属性
    if (tcgetattr(fd, &tty) != 0) {
        perror("Failed to get terminal attributes");
        close(fd);
        return -1;
    }

    // 设置波特率
    cfsetospeed(&tty, baud_rate);        // 设置输出波特率
    cfsetispeed(&tty, baud_rate);        // 设置输入波特率

    // 配置控制标志(c_cflag)
    tty.c_cflag |= (CLOCAL | CREAD);     // CLOCAL: 忽略调制解调器控制线
                                         // CREAD: 启用接收器
    tty.c_cflag &= ~CSIZE;               // 清除数据位设置
    tty.c_cflag |= CS8;                  // 设置数据位为8位
    tty.c_cflag &= ~PARENB;              // 禁用奇偶校验
    tty.c_cflag &= ~CSTOPB;              // 设置停止位为1位（清除CSTOPB表示1位）
    tty.c_cflag &= ~CRTSCTS;             // 禁用硬件流控制

    // 配置本地标志(c_lflag) - 禁用规范模式
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);
    // ICANON: 禁用规范模式（行缓冲）
    // ECHO: 禁用回显
    // ECHOE: 禁用退格字符处理
    // ISIG: 禁用信号字符（如Ctrl+C）

    // 配置输入标志(c_iflag)
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);  // 禁用软件流控制
    tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL);
    // IGNBRK: 忽略中断条件
    // BRKINT: 不产生中断信号
    // PARMRK: 不标记奇偶错误
    // ISTRIP: 不移除第8位
    // INLCR/IGNCR/ICRNL: 禁用回车/换行转换

    // 配置输出标志(c_oflag) - 禁用输出处理
    tty.c_oflag &= ~OPOST;               // 禁用输出处理
    tty.c_oflag &= ~ONLCR;               // 禁用换行到回车+换行转换

    // 配置特殊字符(c_cc)
    tty.c_cc[VMIN] = 20;                  // 最小读取字符数：至少1个字符
    tty.c_cc[VTIME] = 10;                // 等待时间：10*0.1=1秒超时

    // 应用终端配置
    // TCSANOW: 立即应用配置，无需等待输出完成
    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        perror("Failed to set terminal attributes");
        close(fd);
        return -1;
    }

    // 刷新输入输出缓冲区，清除未完成的数据
    tcflush(fd, TCIOFLUSH);

    return fd;  // 返回串口文件描述符
}

/**
 * @brief 串口数据发送函数
 * 
 * @param fd 串口文件描述符
 * @param data 待发送数据指针
 * @param length 数据长度（字节数）
 * @return 成功返回实际发送的字节数，失败返回-1
 * 
 * @note 调用前需确保串口已成功初始化（fd >= 0）
 */
int serial_send(int fd, const char *data, int length) {
    // 参数有效性检查
    if (fd < 0 || data == NULL) {
        fprintf(stderr, "Invalid parameters\n");
        return -1;
    }

    // 写入数据到串口
    ssize_t bytes_written = write(fd, data, length);
    if (bytes_written == -1) {
        perror("Failed to write to serial port");
        return -1;
    }

    return (int)bytes_written;  // 返回实际写入的字节数
}

/**
 * @brief 串口数据接收函数
 * 
 * @param fd 串口文件描述符
 * @param buffer 接收数据缓冲区指针
 * @param max_length 缓冲区最大容量
 * @return 成功返回实际读取的字节数，超时返回0，失败返回-1
 * 
 * @note 该函数在阻塞模式下工作，根据VMIN/VTIME设置等待数据
 */
int serial_receive(int fd, char *buffer, int max_length) {
    // 参数有效性检查
    if (fd < 0 || buffer == NULL || max_length <= 0) {
        fprintf(stderr, "Invalid parameters\n");
        return -1;
    }

    // 从串口读取数据，预留1字节用于字符串结束符
    ssize_t bytes_read = read(fd, buffer, max_length - 1);
    if (bytes_read == -1) {
        perror("Failed to read from serial port");
        return -1;
    }

    buffer[bytes_read] = '\0';  // 添加字符串结束符，便于打印
    return (int)bytes_read;     // 返回实际读取的字节数
}

/**
 * @brief 打印串口配置信息函数
 * 
 * @param fd 串口文件描述符
 * @note 用于调试和确认串口配置是否正确
 */
void print_serial_config(int fd) {
    struct termios tty;
    if (tcgetattr(fd, &tty) != 0) {
        perror("tcgetattr");
        return;
    }

    // 获取并打印波特率
    speed_t ispeed = cfgetispeed(&tty);
    speed_t ospeed = cfgetospeed(&tty);
    printf("Baud rate   : %d\n", (int)ispeed);

    // 解析并打印数据位
    printf("Data bits   : ");
    switch (tty.c_cflag & CSIZE) {
        case CS5: printf("5\n"); break;
        case CS6: printf("6\n"); break;
        case CS7: printf("7\n"); break;
        case CS8: printf("8\n"); break;
        default: printf("Unknown\n");
    }

    // 解析并打印校验位
    printf("Parity      : ");
    if (tty.c_cflag & PARENB) {
        if (tty.c_cflag & PARODD)
            printf("Odd\n");      // 奇校验
        else
            printf("Even\n");     // 偶校验
    } else {
        printf("None\n");         // 无校验
    }

    // 解析并打印停止位
    printf("Stop bits   : %d\n", (tty.c_cflag & CSTOPB) ? 2 : 1);

    // 解析并打印流控制
    printf("Flow control: %s\n", (tty.c_cflag & CRTSCTS) ? "Hardware" : "None");
}

/**
 * @brief 二进制转十六进制字符串函数
 * 
 * @param binary 二进制数据指针
 * @param binary_len 二进制数据长度
 * @param hex 输出的十六进制字符串缓冲区
 * @param hex_len 输出缓冲区大小
 */
void binary2hex(const uint8_t *binary, int binary_len, uint8_t *hex, int hex_len) {
    const char hex_chars[] = "0123456789ABCDEF";
    for (int i = 0; i < binary_len && 2 * i < hex_len; i++) {
        hex[2 * i] = hex_chars[(binary[i] >> 4) & 0x0F];
        hex[2 * i + 1] = hex_chars[binary[i] & 0x0F];
    }
}

/**
 * @brief 数据接收线程函数
 * 
 * @param arg 传入的串口文件描述符指针
 * @return NULL
 * 
 * @details 该线程使用poll()机制持续监听串口，一旦有数据到达立即读取并打印
 *          线程通过全局标志running控制生命周期
 */
void *receive_thread(void *arg) {
    int fd = *(int *)arg;          // 从参数获取串口文件描述符
    uint8_t buf[BUFFER_SIZE];      // 接收缓冲区（二进制）
    uint8_t cbuf[BUFFER_SIZE * 2]; // 十六进制转换缓冲区

    // 持续循环接收数据，直到running标志变为0
    while (running && fd > 0) {
        struct pollfd fds;
        fds.fd = fd;
        fds.events = POLLIN;

        // 使用poll等待串口可读，超时时间5000毫秒
        int ret = poll(&fds, 1, 5000);
        if (ret <= 0) {
            // 超时或错误，继续循环检查running标志
            continue;
        }

        // 检查是否有可读事件
        if (!(fds.revents & POLLIN)) {
            continue;
        }

        // 从串口读取数据
        int bytes = read(fd, buf, BUFFER_SIZE);
        if (bytes <= 0) {
            continue;
        }

        // 将二进制数据转换为十六进制字符串
        binary2hex(buf, bytes, cbuf, 2 * bytes);
        cbuf[bytes * 2] = '\0';

        // 打印接收到的数据（十六进制格式）
        printf("Received %d bytes: ", bytes);
        for (int i = 0; i < bytes; i++) {
            printf("%.2X ", buf[i]);
        }
        printf("\n");

        // 同时打印ASCII格式（如果是可打印字符）
        printf("ASCII: ");
        for (int i = 0; i < bytes; i++) {
            if (buf[i] >= 32 && buf[i] <= 126) {
                printf("%c", buf[i]);
            } else {
                printf(".");
            }
        }
        printf("\n");
    }

    return NULL;
}

/**
 * @brief 主函数 - 程序入口
 * 
 * @return EXIT_SUCCESS表示正常退出，EXIT_FAILURE表示异常退出
 */
int main(void) {
    // 注册SIGINT信号处理函数，实现优雅退出
    signal(SIGINT, handle_signal);

    // 初始化串口
    printf("Initializing serial port: %s\n", SERIAL_PORT);
    serial_fd = serial_init(SERIAL_PORT, BAUD_RATE);
    if (serial_fd < 0) {
        fprintf(stderr, "Failed to initialize serial port\n");
        return EXIT_FAILURE;
    }

    // 打印串口配置信息
    printf("Serial port initialized successfully\n");
    print_serial_config(serial_fd);

    // 创建接收线程
    pthread_t tid;
    if (pthread_create(&tid, NULL, receive_thread, &serial_fd) != 0) {
        perror("Failed to create receive thread123");
        close(serial_fd);
        return EXIT_FAILURE;
    }

    // 提示用户操作方式
    printf("\nEnter message to send (type 'quit' to exit):\n");

    char input[BUFFER_SIZE];  // 用户输入缓冲区
    
    // 主循环：读取用户输入并发送
    while (running) {
        printf("> ");         // 命令行提示符
        fflush(stdout);       // 刷新输出缓冲区，确保提示符立即显示

        // 读取用户输入
        if (fgets(input, BUFFER_SIZE, stdin) == NULL) {
            if (running) {
                perror("Failed to read input11");
            }
            break;
        }

        // 移除换行符，将其替换为字符串结束符
        input[strcspn(input, "\n")] = '\0';

        // 检查退出命令
        if (strcmp(input, "quit") == 0) {
            printf("Exiting...\n");
            running = 0;
            break;
        }

        // 添加换行符，便于接收端识别消息结束
        strcat(input, "\n");
        
        // 发送数据到串口
        int bytes_sent = serial_send(serial_fd, input, strlen(input));
        if (bytes_sent > 0) {
            printf("Sent %d bytes: %s", bytes_sent, input);
        } else {
            fprintf(stderr, "Failed to send data\n");
        }
    }

    // 等待接收线程结束
    pthread_join(tid, NULL);
    
    // 关闭串口设备
    close(serial_fd);
    printf("Serial port closed. Program exited.\n");

    return EXIT_SUCCESS;
}

