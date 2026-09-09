#ifndef TERMAGE_TMUX_H
#define TERMAGE_TMUX_H

#include "core/core.h"

#ifdef __cplusplus
extern "C"
{
#endif

int Tmux_Detect(char *const *envp);
termage_status Tmux_Wrap(Buffer *out, const Buffer *raw);

#ifdef __cplusplus
}
#endif

#endif /* TERMAGE_TMUX_H */
