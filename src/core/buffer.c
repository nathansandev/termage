#include "core.h"

#include <stdlib.h>

bool Buffer_Init(Buffer *buffer, size_t capacity)
{
    return Buffer_InitLimited(buffer, capacity, 0U);
}

bool Buffer_InitLimited(Buffer *buffer, size_t capacity, size_t limit)
{
    if (buffer == NULL)
    {
        return false;
    }

    if (limit != 0U && capacity > limit)
    {
        return false;
    }

    buffer->data = NULL;
    buffer->capacity = 0;
    buffer->count = 0;
    buffer->limit = limit;

    if (capacity == 0)
    {
        return true;
    }

    buffer->data = malloc(capacity);

    if (buffer->data == NULL)
    {
        return false;
    }

    buffer->capacity = capacity;

    return true;
}

void Buffer_Destroy(Buffer *buffer)
{
    if (buffer == NULL)
    {
        return;
    }

    free(buffer->data);
    buffer->data = NULL;
    buffer->capacity = 0;
    buffer->count = 0;
    buffer->limit = 0;
}

bool Buffer_SetLimit(Buffer *buffer, size_t limit)
{
    if (buffer == NULL || (limit != 0U &&
                          (buffer->capacity > limit || buffer->count > limit)))
    {
        return false;
    }

    buffer->limit = limit;
    return true;
}

bool Buffer_Reserve(Buffer *buffer, size_t additional)
{
    size_t needed;
    size_t newCapacity;
    uint8_t *newData;

    if (buffer == NULL)
    {
        return false;
    }

    if (additional > SIZE_MAX - buffer->count)
    {
        return false;
    }

    needed = buffer->count + additional;

    if (buffer->limit != 0U && needed > buffer->limit)
    {
        return false;
    }

    if (needed <= buffer->capacity)
    {
        return true;
    }

    newCapacity = buffer->capacity == 0 ? 64 : buffer->capacity;

    while (newCapacity < needed)
    {
        if (newCapacity > SIZE_MAX / 2)
        {
            newCapacity = needed;
            break;
        }

        newCapacity *= 2;
    }

    if (buffer->limit != 0U && newCapacity > buffer->limit)
    {
        newCapacity = buffer->limit;
    }

    newData = realloc(buffer->data, newCapacity);

    if (newData == NULL)
    {
        return false;
    }

    buffer->data = newData;
    buffer->capacity = newCapacity;

    return true;
}

bool Buffer_Append(Buffer *buffer, const void *data, size_t size)
{
    if (buffer == NULL || (size > 0 && data == NULL))
    {
        return false;
    }

    if (!Buffer_Reserve(buffer, size))
    {
        return false;
    }

    if (size > 0)
    {
        memcpy(buffer->data + buffer->count, data, size);
    }

    buffer->count += size;

    return true;
}

bool Buffer_AppendByte(Buffer *buffer, uint8_t byte)
{
    return Buffer_Append(buffer, &byte, 1);
}

bool Buffer_AppendCString(Buffer *buffer, const char *text)
{
    if (text == NULL)
    {
        return false;
    }

    return Buffer_Append(buffer, text, strlen(text));
}

bool Buffer_AppendU32(Buffer *buffer, uint32_t value)
{
    char text[16];
    int length;

    length = snprintf(text, sizeof text, "%u", value);

    if (length < 0 || (size_t)length >= sizeof text)
    {
        return false;
    }

    return Buffer_Append(buffer, text, (size_t)length);
}

void Buffer_Clear(Buffer *buffer)
{
    if (buffer != NULL)
    {
        buffer->count = 0;
    }
}
