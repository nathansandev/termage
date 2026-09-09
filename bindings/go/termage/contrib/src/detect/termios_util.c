#include "detect/termios_util.h"

#include <stddef.h>

bool Termios_SaveRaw(int fd, TermiosSaved *saved)
{
    struct termios raw;

    if (saved == NULL)
    {
        return false;
    }

    saved->active = false;

    if (tcgetattr(fd, &saved->original) != 0)
    {
        return false;
    }

    raw = saved->original;
    raw.c_iflag &= (tcflag_t) ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR |
                                IGNCR | ICRNL | IXON);
    raw.c_oflag &= (tcflag_t) ~OPOST;
    raw.c_lflag &= (tcflag_t) ~(ICANON | ECHO | IEXTEN | ISIG);
    raw.c_cflag &= (tcflag_t) ~(CSIZE | PARENB);
    raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 1;

    if (tcsetattr(fd, TCSANOW, &raw) != 0)
    {
        return false;
    }

    saved->active = true;
    return true;
}

void Termios_Restore(int fd, const TermiosSaved *saved)
{
    if (saved == NULL || !saved->active)
    {
        return;
    }

    (void)tcsetattr(fd, TCSANOW, &saved->original);
}
