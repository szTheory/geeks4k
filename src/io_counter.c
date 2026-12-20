#include "diagnostic.h"

#include <stdio.h>

/* Set the first-seen fields once, then count every access. */
static void record(gx4000_io_bucket *bucket,
                   const gx4000_io_counter_context *context)
{
    if (bucket->count == 0) {
        bucket->first_tick = context->tick;
        bucket->first_fetch = context->fetch;
        bucket->first_line = context->line;
        bucket->first_map = context->map;
    }
    ++bucket->count;
}

void gx4000_io_counter_port_write(gx4000_io_counter *counter, uint16_t port,
                                  const gx4000_io_counter_context *context)
{
    /* Every mask in the port decode is in the high byte, so this key is
     * lossless for the accesses the machine performs. */
    record(&counter->port_write[port >> 8], context);
    ++counter->total_port_write;
}

static void emit_bucket(gx4000_io_counter_emit emit, void *emit_context,
                        const char *tag, unsigned index,
                        const gx4000_io_bucket *bucket)
{
    char line[192];
    snprintf(line, sizeof(line),
             "IO-COUNTER %s index=%02X count=%u first_tick=%llu "
             "first_fetch=%u first_line=%u first_map=%02X",
             tag, index, (unsigned)bucket->count,
             (unsigned long long)bucket->first_tick,
             (unsigned)bucket->first_fetch, (unsigned)bucket->first_line,
             (unsigned)bucket->first_map);
    emit(emit_context, line);
}

void gx4000_io_counter_report(const gx4000_io_counter *counter, uint64_t ticks,
                              gx4000_io_counter_emit emit, void *emit_context)
{
    char line[192];
    snprintf(line, sizeof(line), "IO-COUNTER format=1 enabled=1 ticks=%llu",
             (unsigned long long)ticks);
    emit(emit_context, line);
    snprintf(line, sizeof(line), "IO-COUNTER totals port_write=%llu",
             (unsigned long long)counter->total_port_write);
    emit(emit_context, line);
    for (unsigned index = 0; index < GX4000_IO_COUNTER_PORTS; ++index)
        if (counter->port_write[index].count != 0)
            emit_bucket(emit, emit_context, "port write", index,
                        &counter->port_write[index]);
    emit(emit_context, "IO-COUNTER end");
}
