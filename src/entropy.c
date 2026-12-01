#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <stddef.h>
#include "mbedtls/entropy.h"
int mbedtls_hardware_poll(void *context, unsigned char *output, size_t length, size_t *written) {
    (void)context;
    *written = 0;
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0)
        return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    while (*written < length) {
        ssize_t count = read(fd, output + *written, length - *written);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0) {
            close(fd);
            return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
        }
        *written += (size_t)count;
    }
    close(fd);
    return 0;
}
