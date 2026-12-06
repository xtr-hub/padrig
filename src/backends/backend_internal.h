#ifndef PADRIG_BACKEND_INTERNAL_H
#define PADRIG_BACKEND_INTERNAL_H

#include "padrig/backend.h"

struct padrig_backend {
    padrig_backend_ops_t ops;
    void *ctx;
};

#endif /* PADRIG_BACKEND_INTERNAL_H */
