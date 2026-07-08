#include <iostream>
#include <fcntl.h>
#include <cstring>
#include <unistd.h>
#include <signal.h>
#include <thread>
#include <chrono>

void input_handler(int signal) {
    std::cout << "Received signal " << signal << "\n";
}

int main(int argv, char **argc) {
    int fd = open("/dev/rpipe", O_RDONLY);
    if (fd == -1) {
        std::cerr << "Failed to open pipe " << std::strerror(errno) << "\n";
        return 1;
    }
    __sighandler_t prev = signal(SIGIO, &input_handler);
    if (prev == SIG_ERR) {
        std::cerr << "Failed to set signal handler " << std::strerror(errno) << "\n";
        close(fd);
        return 5;
    }
    int result = fcntl(fd, F_SETOWN, getpid());
    if (result == -1) {
        std::cerr << "Failed to set owner " << std::strerror(errno) << "\n";
        close(fd);
        return 2;
    }
    int current_flag = fcntl(fd, F_GETFL);
    if (current_flag == -1) {
        std::cerr << "Failed to get flags " << std::strerror(errno) << "\n";
        close(fd);
        return 3;
    }
    result = fcntl(fd, F_SETFL, current_flag | FASYNC);
    if (result == -1) {
        std::cerr << "Failed to set flags " << std::strerror(errno) << "\n";
        close(fd);
        return 4;
    }
    while (true) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    close(fd);
    return 0;
}