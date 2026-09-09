#include "codec/codec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    Image *image = NULL;
    Animation *animation = NULL;

    if (Gif_Decode(NULL, data, size, &image) == TERMAGE_STATUS_OK)
    {
        Image_Destroy(image);
    }

    if (Gif_DecodeAnimation(NULL, data, size, &animation) == TERMAGE_STATUS_OK)
    {
        Animation_Destroy(animation);
    }

    return 0;
}

#if !defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION) && !defined(__AFL_LOOP)
int main(void)
{
    uint8_t buffer[4096];
    uint8_t *data = NULL;
    size_t size = 0;
    size_t capacity = 0;

    for (;;)
    {
        size_t readCount = fread(buffer, 1u, sizeof buffer, stdin);

        if (readCount == 0u)
        {
            if (ferror(stdin) != 0)
            {
                free(data);
                return 1;
            }

            break;
        }

        if (readCount > SIZE_MAX - size)
        {
            free(data);
            return 1;
        }

        if (size + readCount > capacity)
        {
            size_t newCapacity = capacity == 0u ? 4096u : capacity;
            uint8_t *newData;

            while (newCapacity < size + readCount)
            {
                if (newCapacity > SIZE_MAX / 2u)
                {
                    newCapacity = size + readCount;
                    break;
                }

                newCapacity *= 2u;
            }

            newData = realloc(data, newCapacity);

            if (newData == NULL)
            {
                free(data);
                return 1;
            }

            data = newData;
            capacity = newCapacity;
        }

        memcpy(data + size, buffer, readCount);
        size += readCount;
    }

    (void)LLVMFuzzerTestOneInput(data, size);
    free(data);

    return 0;
}
#endif
