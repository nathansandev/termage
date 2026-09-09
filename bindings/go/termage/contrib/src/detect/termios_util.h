#ifndef TERMAGE_TERMIOS_UTIL_H
#define TERMAGE_TERMIOS_UTIL_H

#include <stdbool.h>

#include <termios.h>

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct TermiosSaved
{
    struct termios original;
    bool active;
} TermiosSaved;

bool Termios_SaveRaw(int fd, TermiosSaved *saved);
void Termios_Restore(int fd, const TermiosSaved *saved);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_TERMIOS_UTIL_H */
