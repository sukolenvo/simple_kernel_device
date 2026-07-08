#include <iostream>
#include <fcntl.h>
#include <cstring>
#include <sys/ioctl.h>
#include "dev_ioctl.h"

int main(int argc, char **argv) {
    if (argc == 1) {
        std::cerr << "Missing cmd argument. Usage ./main cmd [path]\n";
        return 2;
    }
    const char *path = "/dev/cskull";
    if (argc > 2) {
        path = argv[2];
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0 ) {
        std::cerr << "Error opening device: " << std::strerror(errno) << "\n";
        return 1;
    }
    char* cmd_str = argv[1];
    try {
        int cmd = std::stoi(cmd_str);
        int val, result;

        switch (cmd) {
            case 1: {
                val = 14;
                result = ioctl(fd, YA_IOC_S_QUANTUM, &val);
                if (result < 0) {
                    std::cerr << "IOC Set error: " << result << ". Errno: " << std::strerror(errno) << "\n";
                } else {
                    std::cout << "IOC Set result: " << result << "\n";
                }
                break;
            }
            case 3:
                result = ioctl(fd, YA_IOC_T_QUANTUM, 77);
                if (result < 0) {
                    std::cerr << "IOC Tell error: " << result << ". Errno: " << std::strerror(errno) << "\n";
                } else {
                    std::cout << "IOC Tell result: " << result << "\n";
                }
                break;
            case 7:
                val = 0;
                result = ioctl(fd, YA_IOC_G_QUANTUM, &val);
                if (result < 0) {
                    std::cerr << "IOC Get error: " << result << ". Errno: " << std::strerror(errno) << "\n";
                } else {
                    std::cout << "IOC Get result: " << val << ", op result: " << result << "\n";
                }
                break;
            case 5:
                val = 0;
                result = ioctl(fd, YA_IOC_Q_QUANTUM, &val);
                if (result < 0) {
                    std::cerr << "IOC Query error: " << result << ". Errno: " << std::strerror(errno) << "\n";
                } else {
                    std::cout << "IOC Query result: " << val << ", op result: " << result << "\n";
                }
                break;
            case 9:
                val = 22;
                result = ioctl(fd, YA_IOC_X_QUANTUM, &val);
                if (result < 0) {
                    std::cerr << "IOC Exchange error: " << result << ". Errno: " << std::strerror(errno) << "\n";
                } else {
                    std::cout << "IOC Exchange result: " << val << ", op result: " << result << "\n";
                }
                break;
            case 13:
                result = ioctl(fd, YA_IOC_RESET);
                if (result < 0) {
                    std::cerr << "IOC Reset error: " << result << ". Errno: " << std::strerror(errno) << "\n";
                } else {
                    std::cout << "IOC result result: " << result << "\n";
                }
                break;
            default:
                std::cerr << "Unsupported cmd: " << cmd << "\n";
                return 4;
        } 
    } catch (const std::exception &ex) {
        std::cerr << "Failed to parse cmd: " << ex.what() << "\n";
        return 3;
    }
    return 0;
}