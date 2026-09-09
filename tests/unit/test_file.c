#include "codec/codec.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define CHECK(condition)                                                        \
    do                                                                          \
    {                                                                           \
        if (!(condition))                                                       \
        {                                                                       \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            return 1;                                                           \
        }                                                                       \
    } while (0)

int main(void)
{
    static const uint8_t kContents[] = "termage File_Read test\n";
    char path[128];
    char missingPath[128];
    int descriptor;
    ssize_t written;
    size_t offset;
    uint8_t *data;
    size_t size;
    termage_status status;

    CHECK(snprintf(path, sizeof path, "/tmp/termage-file-%ld.bin", (long)getpid()) > 0);
    CHECK(snprintf(missingPath, sizeof missingPath, "/tmp/termage-missing-%ld.bin",
                   (long)getpid()) > 0);
    (void)unlink(path);
    (void)unlink(missingPath);

    descriptor = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    CHECK(descriptor >= 0);

    offset = 0;

    while (offset < sizeof kContents - 1u)
    {
        do
        {
            written = write(descriptor, kContents + offset,
                            sizeof kContents - 1u - offset);
        } while (written < 0 && errno == EINTR);

        CHECK(written > 0);
        offset += (size_t)written;
    }

    CHECK(close(descriptor) == 0);
    descriptor = -1;

    data = NULL;
    size = 0;
    status = File_Read(path, &data, &size);
    CHECK(status == TERMAGE_STATUS_OK);
    CHECK(size == sizeof kContents - 1u);
    CHECK(memcmp(data, kContents, size) == 0);
    free(data);

    data = (uint8_t *)(uintptr_t)1u;
    size = 123u;
    status = File_Read(missingPath, &data, &size);
    CHECK(status == TERMAGE_STATUS_IO);
    CHECK(data == (uint8_t *)(uintptr_t)1u);
    CHECK(size == 123u);

    data = (uint8_t *)(uintptr_t)1u;
    size = 456u;
    status = File_Read(NULL, &data, &size);
    CHECK(status == TERMAGE_STATUS_INVALID_ARGUMENT);
    CHECK(data == (uint8_t *)(uintptr_t)1u);
    CHECK(size == 456u);

    CHECK(unlink(path) == 0);

    return 0;
}
