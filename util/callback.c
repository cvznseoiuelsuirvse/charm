#include "util/callback.h"
#include "util/log.h"

struct chrm_callback *chrm_callback_add(chrm_list **cb_list, void *listeners, void *userdata) {
  struct chrm_callback cb = {
    .listeners = listeners,
    .userdata = userdata,
    .storage = cb_list,
  };
  chrm_log(CHRM_LOG_DEBUG, "registering new callbacks %p with userdata=%p", listeners, userdata);
  return chrm_list_push(*cb_list, &cb, sizeof(cb));
}

void chrm_callback_remove(struct chrm_callback *cb) {
  chrm_log(CHRM_LOG_DEBUG, "removing callbacks %p with userdata=%p", cb->listeners, cb->userdata);
  chrm_list_remove(cb->storage, cb);
}
