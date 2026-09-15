#include "codec.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static bool File_Grow(uint8_t **buffer, size_t *capacity, size_t needed)
{
    size_t newCapacity;
    uint8_t *newBuffer;

    if (needed <= *capacity)
    {
        return true;
    }

    newCapacity = *capacity == 0 ? 4096u : *capacity;

    while (newCapacity < needed)
    {
        if (newCapacity > SIZE_MAX / 2u)
        {
            newCapacity = needed;
            break;
        }

        newCapacity *= 2u;
    }

    newBuffer = realloc(*buffer, newCapacity);

    if (newBuffer == NULL)
    {
        return false;
    }

    *buffer = newBuffer;
    *capacity = newCapacity;

    return true;
}

termage_status File_Read(const char *path, uint8_t **outData, size_t *outSize)
{
    return File_ReadWithMetadata(path, outData, outSize, NULL);
}

termage_status File_ReadWithMetadata(const char *path, uint8_t **outData,
                                     size_t *outSize, struct stat *outFileStat)
{
    int descriptor;
    struct stat fileInfo;
    uint8_t *buffer;
    size_t capacity;
    size_t count;
    const size_t maxBytes = (size_t)TERMAGE_MAX_FILE_BYTES;
    termage_status status;

    if (path == NULL || outData == NULL || outSize == NULL)
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    descriptor = open(path, O_RDONLY);

    if (descriptor < 0)
    {
        return TERMAGE_STATUS_IO;
    }

    if (fstat(descriptor, &fileInfo) < 0)
    {
        (void)close(descriptor);
        return TERMAGE_STATUS_IO;
    }

    if (fileInfo.st_size < 0 || (uintmax_t)fileInfo.st_size > (uintmax_t)maxBytes)
    {
        (void)close(descriptor);
        return TERMAGE_STATUS_IO;
    }

    buffer = NULL;
    capacity = 0;
    count = 0;
    status = TERMAGE_STATUS_OK;

    for (;;)
    {
        ssize_t readCount;

        if (count == capacity)
        {
            size_t needed;

            if (count == maxBytes)
            {
                uint8_t extraByte;

                do
                {
                    readCount = read(descriptor, &extraByte, 1u);
                } while (readCount < 0 && errno == EINTR);

                if (readCount < 0)
                {
                    status = TERMAGE_STATUS_IO;
                    break;
                }

                if (readCount > 0)
                {
                    status = TERMAGE_STATUS_IO;
                    break;
                }

                break;
            }

            needed = count + 1u;

            if (!File_Grow(&buffer, &capacity, needed))
            {
                status = TERMAGE_STATUS_OUT_OF_MEMORY;
                break;
            }
        }

        do
        {
            readCount = read(descriptor, buffer + count, capacity - count);
        } while (readCount < 0 && errno == EINTR);

        if (readCount < 0)
        {
            status = TERMAGE_STATUS_IO;
            break;
        }

        if (readCount == 0)
        {
            break;
        }

        count += (size_t)readCount;

        if (count > maxBytes)
        {
            status = TERMAGE_STATUS_IO;
            break;
        }
    }

    if (close(descriptor) < 0 && status == TERMAGE_STATUS_OK)
    {
        status = TERMAGE_STATUS_IO;
    }

    if (status != TERMAGE_STATUS_OK)
    {
        free(buffer);
        return status;
    }

    if (count == 0)
    {
        free(buffer);
        buffer = NULL;
    }

    *outData = buffer;
    *outSize = count;

    if (outFileStat != NULL)
    {
        *outFileStat = fileInfo;
    }

    return TERMAGE_STATUS_OK;
}
