#include <fcntl.h>
#include <iostream>
#include <cstring>
#include <poll.h>
#include <thread>
#include <chrono>

int main(int argv, char **argc) {
    std::cout << "Poll test\n";
    const char *path = "/dev/rpipe";
    int fd = open(path, O_RDWR);
    if (fd == -1) {
        std::cerr << "Failed to open " << path << ": " << std::strerror(errno) << "\n";
        return 1;
    }
    pollfd poll_fd = {
        .fd = fd,
        .events = POLLIN,
        .revents = 0
    };
    while (true)
    {
        int count = poll(&poll_fd, 1, -1);
        if (count != 1) {
            std::cerr << "Failed to poll: " << count << "\n";
            return 2;
        }
        if (poll_fd.revents & POLLIN) {
            std::cout << "Received POLLIN result\n";
        }
        if (poll_fd.revents & POLLOUT) {
            std::cout << "Received POLLOUT result\n";
        }
        if (poll_fd.revents & ~poll_fd.events) {
            std::cout << "Received revents " << poll_fd.revents << "\n";
        }
        poll_fd.revents = 0;
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    return 0;
}