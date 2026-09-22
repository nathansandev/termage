#include <termage.h>

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct capture
{
    unsigned char data[4096];
    size_t size;
    unsigned int calls;
} capture;

static int capture_write(void *user_data, const void *data, size_t size)
{
    capture *sink = (capture *)user_data;
    if (sink->size > sizeof(sink->data) || size > sizeof(sink->data) - sink->size)
    {
        return 1;
    }
    if (size != 0U)
    {
        memcpy(sink->data + sink->size, data, size);
    }
    sink->size += size;
    sink->calls += 1U;
    return 0;
}

static int contains_bytes(const capture *sink,
                          const unsigned char *needle,
                          size_t needle_size)
{
    size_t offset;

    if (needle_size == 0U || sink->size < needle_size)
    {
        return 0;
    }
    for (offset = 0U; offset + needle_size <= sink->size; ++offset)
    {
        if (memcmp(sink->data + offset, needle, needle_size) == 0)
        {
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    int result = 1;
    termage_context *context = NULL;
    termage_image *image = NULL;
    capture sink = {0};
    termage_config config = {0};
    const uint8_t pixels[4U * 2U * 4U] = {
        255U, 0U, 0U, 255U, 255U, 0U, 0U, 255U,
        255U, 0U, 0U, 255U, 255U, 0U, 0U, 255U,
        0U, 255U, 0U, 255U, 0U, 255U, 0U, 255U,
        0U, 255U, 0U, 255U, 0U, 255U, 0U, 255U,
    };
    const unsigned char sgr[] = "38;2;255;0;0";
    const unsigned char block[] = {0xE2U, 0x96U, 0x80U};
    const unsigned char reset[] = {0x1BU, '[', '0', 'm', '\n'};

    if (strcmp(termage_version(), TERMAGE_VERSION_STRING) != 0)
    {
        goto cleanup;
    }

    config.write_fd = -1;
    config.write_fn = capture_write;
    config.write_user_data = &sink;
    config.protocol_override = (int)TERMAGE_PROTOCOL_HALFBLOCK;
    config.color_depth_hint = 24;
    config.background_rgba = 0xFF000000U;

    if (termage_context_create(&context, &config) != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    if (termage_image_create_rgba(context, pixels, 4U, 2U, 16U, &image)
        != TERMAGE_STATUS_OK)
    {
        goto cleanup;
    }

    {
        const termage_placement placement = {
            4U, 2U, 0, -1, -1, 0, 0U, 0U
        };
        if (termage_draw(context, image, &placement) != TERMAGE_STATUS_OK
            || termage_flush(context) != TERMAGE_STATUS_OK)
        {
            goto cleanup;
        }
    }

    {
        termage_protocol protocol = TERMAGE_PROTOCOL_NONE;
        if (termage_context_get_protocol(context, &protocol) != TERMAGE_STATUS_OK
            || protocol != TERMAGE_PROTOCOL_HALFBLOCK)
        {
            goto cleanup;
        }
    }

    if (sink.calls == 0U || sink.size == 0U
        || !contains_bytes(&sink, sgr, sizeof(sgr) - 1U)
        || !contains_bytes(&sink, block, sizeof(block))
        || !contains_bytes(&sink, reset, sizeof(reset)))
    {
        goto cleanup;
    }

    result = 0;

cleanup:
    termage_image_destroy(image);
    termage_context_destroy(context);
    if (result != 0)
    {
        fputs("release C consumer failed\n", stderr);
    }
    return result;
}
