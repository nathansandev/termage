#include "core.h"

const char *termage_version(void)
{
    return TERMAGE_VERSION_STRING;
}

const char *termage_status_string(termage_status status)
{
    switch (status)
    {
    case TERMAGE_STATUS_OK:
        return "ok";
    case TERMAGE_STATUS_INVALID_ARGUMENT:
        return "invalid argument";
    case TERMAGE_STATUS_OUT_OF_MEMORY:
        return "out of memory";
    case TERMAGE_STATUS_IO:
        return "io error";
    case TERMAGE_STATUS_TIMEOUT:
        return "timeout";
    case TERMAGE_STATUS_UNSUPPORTED:
        return "unsupported";
    case TERMAGE_STATUS_DECODE:
        return "decode error";
    case TERMAGE_STATUS_ENCODE:
        return "encode error";
    case TERMAGE_STATUS_PROTOCOL:
        return "protocol error";
    case TERMAGE_STATUS_WOULD_BLOCK:
        return "would block";
    default:
        return "unknown";
    }
}

const char *StatusString(termage_status status)
{
    return termage_status_string(status);
}
