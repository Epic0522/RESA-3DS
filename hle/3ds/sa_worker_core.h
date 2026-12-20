#ifndef SA_WORKER_CORE_H
#define SA_WORKER_CORE_H
#include <3ds.h>
/* Match the trilogy's New3DS audio/IO workers. Some HBL launch contexts do
 * not grant core 2: retain the existing default-core path in that case. */
static inline Thread sa_worker_create(ThreadFunc fn, void *arg, size_t stack,
                                     int priority, int *selected_core)
{
    Thread t=threadCreate(fn,arg,stack,priority,2,false);
    *selected_core=2;
    if(!t){*selected_core=-2;t=threadCreate(fn,arg,stack,priority,-2,false);}
    return t;
}
#endif
