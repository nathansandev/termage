#include "passthrough/tmux.h"

#include <string.h>

static bool Tmux_EnvSet(char *const *envp, const char *name)
{
    size_t nameLength;
    size_t index;

    if (envp == NULL || name == NULL)
    {
        return false;
    }

    nameLength = strlen(name);

    for (index = 0; envp[index] != NULL; ++index)
    {
        const char *entry = envp[index];
        const char *equals = strchr(entry, '=');
        size_t entryNameLength = equals == NULL
                                     ? strlen(entry)
                                     : (size_t)(equals - entry);

        if (entryNameLength == nameLength &&
            memcmp(entry, name, nameLength) == 0)
        {
            return true;
        }
    }

    return false;
}

static bool Tmux_FindStringEnd(const uint8_t *data, size_t size, size_t start,
                               size_t *end)
{
    size_t index;
    uint8_t introducer;

    if (data == NULL || end == NULL || start >= size || data[start] != 0x1Bu ||
        size - start < 2u)
    {
        return false;
    }

    introducer = data[start + 1u];
    index = start + 2u;

    while (index < size)
    {
        if (data[index] == 0x1Bu)
        {
            if (size - index < 2u)
            {
                return false;
            }

            if (data[index + 1u] == (uint8_t)'\\')
            {
                *end = index + 2u;
                return true;
            }

            index += 1u;
            continue;
        }

        if (introducer == (uint8_t)']' && data[index] == 0x07u)
        {
            *end = index + 1u;
            return true;
        }

        index += 1u;
    }

    return false;
}

static bool Tmux_FindSequenceEnd(const uint8_t *data, size_t size,
                                 size_t start, size_t *end)
{
    uint8_t introducer;
    size_t index;

    if (data == NULL || end == NULL || start >= size || data[start] != 0x1Bu ||
        size - start < 2u)
    {
        return false;
    }

    introducer = data[start + 1u];

    if (introducer == 0x1Bu)
    {
        return false;
    }

    if (introducer == (uint8_t)'[')
    {
        index = start + 2u;

        while (index < size)
        {
            if (data[index] >= 0x40u && data[index] <= 0x7Eu)
            {
                *end = index + 1u;
                return true;
            }

            if (data[index] == 0x1Bu)
            {
                return false;
            }

            index += 1u;
        }

        return false;
    }

    if (introducer == (uint8_t)']' || introducer == (uint8_t)'P' ||
        introducer == (uint8_t)'_' || introducer == (uint8_t)'^')
    {
        return Tmux_FindStringEnd(data, size, start, end);
    }

    if (introducer >= 0x20u && introducer <= 0x2Fu)
    {
        index = start + 1u;

        while (index < size)
        {
            if (data[index] >= 0x20u && data[index] <= 0x2Fu)
            {
                index += 1u;
                continue;
            }

            if (data[index] >= 0x30u && data[index] <= 0x7Eu)
            {
                *end = index + 1u;
                return true;
            }

            return false;
        }

        return false;
    }

    *end = start + 2u;
    return true;
}

static bool Tmux_AppendWrapped(Buffer *out, const uint8_t *data, size_t size)
{
    size_t index;

    if (!Buffer_AppendCString(out, "\x1bPtmux;"))
    {
        return false;
    }

    for (index = 0; index < size; ++index)
    {
        if (data[index] == 0x1Bu && !Buffer_AppendByte(out, 0x1Bu))
        {
            return false;
        }

        if (!Buffer_AppendByte(out, data[index]))
        {
            return false;
        }
    }

    return Buffer_AppendCString(out, "\x1b\\");
}

int Tmux_Detect(char *const *envp)
{
    return Tmux_EnvSet(envp, "TMUX") ? 1 : 0;
}

termage_status Tmux_Wrap(Buffer *out, const Buffer *raw)
{
    const uint8_t *data;
    size_t index;
    size_t plainStart;

    if (out == NULL || raw == NULL || out == raw ||
        (raw->count > 0u && raw->data == NULL))
    {
        return TERMAGE_STATUS_INVALID_ARGUMENT;
    }

    if (raw->count == 0u)
    {
        return TERMAGE_STATUS_OK;
    }

    data = raw->data;
    index = 0;
    plainStart = 0;

    while (index < raw->count)
    {
        size_t end;

        if (data[index] != 0x1Bu)
        {
            index += 1u;
            continue;
        }

        if (!Tmux_FindSequenceEnd(data, raw->count, index, &end))
        {
            if (!Buffer_Append(out, data + plainStart, raw->count - plainStart))
            {
                return TERMAGE_STATUS_OUT_OF_MEMORY;
            }

            return TERMAGE_STATUS_OK;
        }

        if (!Buffer_Append(out, data + plainStart, index - plainStart) ||
            !Tmux_AppendWrapped(out, data + index, end - index))
        {
            return TERMAGE_STATUS_OUT_OF_MEMORY;
        }

        index = end;
        plainStart = end;
    }

    if (!Buffer_Append(out, data + plainStart, raw->count - plainStart))
    {
        return TERMAGE_STATUS_OUT_OF_MEMORY;
    }

    return TERMAGE_STATUS_OK;
}
