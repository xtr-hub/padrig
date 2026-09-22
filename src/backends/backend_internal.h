#ifndef VPAD_BACKEND_INTERNAL_H
#define VPAD_BACKEND_INTERNAL_H

#include "vpad/backend.h"

struct vpad_backend {
    vpad_backend_ops_t ops;
    void *ctx;
};

#endif /* VPAD_BACKEND_INTERNAL_H */
