#include <iostream>
#include <fcntl.h>
#include <cstring>
#include <unistd.h>
#include <sys/mman.h>
#include <format>

int main(int argv, char **argc) {
    int fd = open("/dev/cskull1", O_RDONLY);
    if (fd == -1) {
        std::cerr << "Failed to open device: " << std::strerror(errno) << "\n";
        return 1;
    }
    long page_size = sysconf(_SC_PAGESIZE);
    void *mapped_data = mmap(nullptr, page_size, PROT_READ, MAP_SHARED, fd, 0);
    if (mapped_data == MAP_FAILED) {
        std::cerr << "Failed to map: " << std::strerror(errno) << "\n";
        close(fd);
        return 2;
    }
    close(fd);

    auto *content = static_cast<const char*>(mapped_data);

    for (int r = 0; r < 5; r++) {
        std::cout << std::format("{:06x}", r * 16);
        for (int c = 0; c < 16; c++) {
            std::cout << std::format(" {:02x}", content[r * 16 + c]);
        }
        std::cout << " ";
        for (int c = 0; c < 16; c++) {
            char value = content[r * 16 + c];
            std::cout << (std::isprint(value) ? value : '.');
        }
        std::cout << "\n";
    }

    std::cout << "Test mmap\n";
    return 0;
}