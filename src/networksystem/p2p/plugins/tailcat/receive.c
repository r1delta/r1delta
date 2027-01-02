// Keep empty game-socket polls out of the Go runtime on Wine.
#define R1P_EXPORT_RECV
#include "../r1p_plugin.h"

// Go publishes queue transitions under its mutex, including close events.
uint32_t tailcat_queue_ready;
extern int32_t tailcat_dequeue(uint64_t *, uint32_t *, uint8_t *, uint32_t, uint32_t *);

int32_t r1p_recv(uint64_t *peer, uint32_t *flags, uint8_t *buffer, uint32_t capacity, uint32_t *length)
{
    if (!__atomic_load_n(&tailcat_queue_ready, __ATOMIC_ACQUIRE))
        return !peer || !flags || !length || (!buffer && capacity) ? R1P_ERR_ARG : R1P_OK;
    return tailcat_dequeue(peer, flags, buffer, capacity, length);
}
