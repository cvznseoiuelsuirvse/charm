#ifndef CHARM_UTIL_SIGNAL_H
#define CHARM_UTIL_SIGNAL_H

typedef void (*chrm_signal_handler)(int signal, void *userdata);
void chrm_signal_handler_add(int signal, chrm_signal_handler handler, void *userdata);
void chrm_signal_dispatch(void);

#endif
