#include <iostream>
#include <cstring>
#include <fcntl.h>
#include <linux/aio_abi.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdint.h>
#include <vector>
#include <format>

int main(int argv, char **argc) {
    int fd = open("/dev/rskull", O_RDONLY);
    if (fd == -1) {
        std::cerr << "Failed to open file: " << std::strerror(errno) << "\n";
        return 1;
    }
    aio_context_t aio_context = 0;
    int err = syscall(SYS_io_setup, 10, &aio_context);
    if (err < 0) {
        std::cerr << "Failed to setup AIO: " << std::strerror(errno) << "\n";
        close(fd);
        return 2;
    }

    unsigned long page_size = sysconf(_SC_PAGE_SIZE);
    void* buffer = nullptr;
    err = posix_memalign(&buffer, page_size, page_size);
    if (err) {
        std::cerr << "Failed to allocate buffer: " << std::strerror(errno) << "\n";
        syscall(SYS_io_destroy, aio_context);
        close(fd);
        return 3;
    }
    std::memset(buffer, 0, page_size);

    std::string request_id = "read_1";
    iocb control_block{
        .aio_data = reinterpret_cast<uint64_t>(&request_id),
        .aio_lio_opcode = IOCB_CMD_PREAD,
        .aio_fildes = fd,
        .aio_buf = reinterpret_cast<uint64_t>(buffer),
        .aio_nbytes = page_size,
        .aio_offset = 0,
    };
    iocb *cbs[1] = {&control_block}; 
    int res = syscall(SYS_io_submit, aio_context, 1, cbs);
    if (res != 1) {
        if (res == 0) {
            std::cerr << "Failed to submit AIO request\n";
        } else {
            std::cerr << "Failed to submit AIO request: " << std::strerror(errno) << "\n";
        }
        std::free(buffer);
        syscall(SYS_io_destroy, aio_context);
        close(fd);
        return 4;
    }

    std::vector<io_event> events(10);
    int processed = syscall(SYS_io_getevents, aio_context, 1, events.size(), events.data(), nullptr);
    if (processed < 0) {
        std::cerr << "Failed to poll events: " << std::strerror(errno) << "\n";
        std::free(buffer);
        syscall(SYS_io_destroy, aio_context);
        close(fd);
        return 5;
    }
    io_event event = events.at(0);
    auto *event_data = reinterpret_cast<const std::string*>(event.data);
    std::cout << "Received event " << *event_data << ". Bytes: " << event.res << "\n";

    char *content = reinterpret_cast<char*>(buffer);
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

    std::free(buffer);
    syscall(SYS_io_destroy, aio_context);
    close(fd);
    return 0;
}