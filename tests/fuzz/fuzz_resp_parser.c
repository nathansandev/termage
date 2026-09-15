#include "detect/resp_parser.h"

#include <stddef.h>
#include <stdint.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    RespParser parser;
    RespEvent event;
    size_t index;

    if (!RespParser_Init(&parser))
    {
        return 0;
    }

    for (index = 0; index < size; ++index)
    {
        RespParser_Feed(&parser, data[index]);

        while (RespParser_Poll(&parser, &event))
        {
            if (event.kind == RespEvent_Passthrough)
            {
                (void)event.byte;
            }
        }
    }

    RespParser_Finish(&parser);
    while (RespParser_Poll(&parser, &event))
    {
        if (event.kind == RespEvent_Passthrough)
        {
            (void)event.byte;
        }
    }

    RespParser_Destroy(&parser);
    return 0;
}
