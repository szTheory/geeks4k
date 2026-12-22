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

void gx4000_io_counter_port_read(gx4000_io_counter *counter, uint16_t port,
                                 const gx4000_io_counter_context *context)
{
    /* Every mask in the port decode is in the high byte, so this key is
     * lossless for the accesses the machine performs. */
    record(&counter->port_read[port >> 8], context);
    ++counter->total_port_read;
}

void gx4000_io_counter_port_write(gx4000_io_counter *counter, uint16_t port,
                                  const gx4000_io_counter_context *context)
{
    record(&counter->port_write[port >> 8], context);
    ++counter->total_port_write;
}

void gx4000_io_counter_crtc_select(gx4000_io_counter *counter, uint8_t value,
                                   const gx4000_io_counter_context *context)
{
    record(&counter->crtc_select[value & 31], context);
    ++counter->total_crtc_select;
}

void gx4000_io_counter_crtc_write(gx4000_io_counter *counter, unsigned select,
                                  uint8_t value,
                                  const gx4000_io_counter_context *context)
{
    record(&counter->crtc_write[select & 31], context);
    ++counter->total_crtc_write;
    gx4000_io_counter_value(counter, select, value, context);
}

void gx4000_io_counter_crtc_read(gx4000_io_counter *counter, unsigned source,
                                 const gx4000_io_counter_context *context)
{
    record(&counter->crtc_read[source & 7], context);
    ++counter->total_crtc_read;
}

void gx4000_io_counter_ppi_read(gx4000_io_counter *counter, unsigned reg,
                                const gx4000_io_counter_context *context)
{
    record(&counter->ppi_read[reg & 3], context);
    ++counter->total_ppi_read;
}

void gx4000_io_counter_ppi_write(gx4000_io_counter *counter, unsigned reg,
                                 const gx4000_io_counter_context *context)
{
    record(&counter->ppi_write[reg & 3], context);
    ++counter->total_ppi_write;
}

void gx4000_io_counter_psg_drive(gx4000_io_counter *counter, unsigned kind,
                                 const gx4000_io_counter_context *context)
{
    record(&counter->psg_drive[kind], context);
    ++counter->total_psg_drive;
}

void gx4000_io_counter_gate_array(gx4000_io_counter *counter, uint8_t value,
                                  const gx4000_io_counter_context *context)
{
    record(&counter->gate_array[value >> 6], context);
    ++counter->total_gate_array;
}

void gx4000_io_counter_upper_bank(gx4000_io_counter *counter,
                                  const gx4000_io_counter_context *context)
{
    record(&counter->upper_bank, context);
    ++counter->total_upper_bank;
}

void gx4000_io_counter_asic_read(gx4000_io_counter *counter, uint16_t address,
                                 const gx4000_io_counter_context *context)
{
    record(&counter->asic_page_read[(address >> 12) & 3], context);
    /* The register page is 0x6000-0x6FFF only; the mapped window is 16 KiB,
     * so an unguarded (address - 0x6000) >> 2 would run off the table. */
    if (address >= 0x6000 && address < 0x7000)
        record(&counter->asic_register_read[(address - 0x6000) >> 2], context);
    ++counter->total_asic_read;
}

void gx4000_io_counter_asic_write(gx4000_io_counter *counter, uint16_t address,
                                  const gx4000_io_counter_context *context)
{
    record(&counter->asic_page_write[(address >> 12) & 3], context);
    if (address >= 0x6000 && address < 0x7000)
        record(&counter->asic_register_write[(address - 0x6000) >> 2], context);
    ++counter->total_asic_write;
}

void gx4000_io_counter_value(gx4000_io_counter *counter, unsigned reg,
                             uint8_t value,
                             const gx4000_io_counter_context *context)
{
    switch (reg) {
    case 3: record(&counter->r3[value], context); break;
    case 8: record(&counter->r8[value], context); break;
    case 10: record(&counter->r10[value], context); break;
    case 11: record(&counter->r11[value], context); break;
    default: break;
    }
}

void gx4000_io_counter_ay(gx4000_io_counter *counter, unsigned kind,
                          unsigned index,
                          const gx4000_io_counter_context *context)
{
    if (kind == GX4000_IO_AY_SELECT)
        record(&counter->ay_select[index & 15], context);
    else
        record(&counter->ay_data[index & 15], context);
}

void gx4000_io_counter_dma(gx4000_io_counter *counter, unsigned kind,
                           const gx4000_io_counter_context *context)
{
    record(&counter->dma[kind], context);
    switch (kind) {
    case GX4000_DMA_LINE: ++counter->total_dma_line; break;
    case GX4000_DMA_ACTIVE_LINE: ++counter->total_dma_active_line; break;
    case GX4000_DMA_SLOT: ++counter->total_dma_slot; break;
    case GX4000_DMA_LOAD: ++counter->total_dma_load; break;
    default: break;
    }
}

/* Wrapping append with a saturating count. The index is an unsigned counter
 * modulo a compile-time capacity, so no caller value reaches an array bound. */
void gx4000_io_counter_fetch_ring(gx4000_io_counter *counter,
                                  const gx4000_fetch *fetch,
                                  const gx4000_io_counter_context *context)
{
    (void)context;
    gx4000_pc_ring *ring = &counter->pc_ring;
    ring->entry[ring->next] = *fetch;
    ring->next = (ring->next + 1) % GX4000_DIAGNOSTIC_PC_RING;
    if (ring->count < GX4000_DIAGNOSTIC_PC_RING)
        ++ring->count;
}

/* The ordered I/O ring. It stores the already-masked key and the access value,
 * so a device entry and its ring entry cannot disagree. */
void gx4000_io_counter_io_ring(gx4000_io_counter *counter, unsigned kind,
                               unsigned key, uint8_t value,
                               const gx4000_io_counter_context *context)
{
    gx4000_io_ring *ring = &counter->io_ring;
    gx4000_io_access *entry =
        &ring->entry[ring->next % GX4000_DIAGNOSTIC_IO_RING];
    entry->tick = context->tick;
    entry->fetch = context->fetch;
    entry->line = context->line;
    entry->map = context->map;
    entry->kind = (uint8_t)(kind % GX4000_IO_RING_KINDS);
    entry->key = (uint16_t)key;
    entry->value = value;
    ring->next = (ring->next + 1) % GX4000_DIAGNOSTIC_IO_RING;
    if (ring->count < GX4000_DIAGNOSTIC_IO_RING)
        ++ring->count;
}

static void emit_hex_bucket(gx4000_io_counter_emit emit, void *emit_context,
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

static void emit_dec_bucket(gx4000_io_counter_emit emit, void *emit_context,
                            const char *tag, const char *key, unsigned index,
                            const gx4000_io_bucket *bucket)
{
    char line[192];
    snprintf(line, sizeof(line),
             "IO-COUNTER %s %s=%u count=%u first_tick=%llu first_fetch=%u "
             "first_line=%u first_map=%02X",
             tag, key, index, (unsigned)bucket->count,
             (unsigned long long)bucket->first_tick,
             (unsigned)bucket->first_fetch, (unsigned)bucket->first_line,
             (unsigned)bucket->first_map);
    emit(emit_context, line);
}

static void emit_register_bucket(gx4000_io_counter_emit emit,
                                 void *emit_context, const char *tag,
                                 unsigned index,
                                 const gx4000_io_bucket *bucket)
{
    char line[192];
    snprintf(line, sizeof(line),
             "IO-COUNTER %s address=%04X count=%u first_tick=%llu "
             "first_fetch=%u first_line=%u first_map=%02X",
             tag, 0x6000u + index * 4u, (unsigned)bucket->count,
             (unsigned long long)bucket->first_tick,
             (unsigned)bucket->first_fetch, (unsigned)bucket->first_line,
             (unsigned)bucket->first_map);
    emit(emit_context, line);
}

static void emit_upper_bank(gx4000_io_counter_emit emit, void *emit_context,
                            const gx4000_io_bucket *bucket)
{
    char line[192];
    snprintf(line, sizeof(line),
             "IO-COUNTER upper bank count=%u first_tick=%llu first_fetch=%u "
             "first_line=%u first_map=%02X",
             (unsigned)bucket->count, (unsigned long long)bucket->first_tick,
             (unsigned)bucket->first_fetch, (unsigned)bucket->first_line,
             (unsigned)bucket->first_map);
    emit(emit_context, line);
}

static void emit_dma(gx4000_io_counter_emit emit, void *emit_context,
                     const char *name, const gx4000_io_bucket *bucket)
{
    char line[192];
    snprintf(line, sizeof(line),
             "IO-COUNTER dma kind=%s count=%u first_tick=%llu first_fetch=%u "
             "first_line=%u first_map=%02X",
             name, (unsigned)bucket->count,
             (unsigned long long)bucket->first_tick,
             (unsigned)bucket->first_fetch, (unsigned)bucket->first_line,
             (unsigned)bucket->first_map);
    emit(emit_context, line);
}

void gx4000_io_counter_report(const gx4000_io_counter *counter, uint64_t ticks,
                              gx4000_io_counter_emit emit, void *emit_context)
{
    char line[512];
    snprintf(line, sizeof(line), "IO-COUNTER format=1 enabled=1 ticks=%llu",
             (unsigned long long)ticks);
    emit(emit_context, line);
    snprintf(line, sizeof(line),
             "IO-COUNTER totals port_read=%llu port_write=%llu "
             "crtc_select=%llu crtc_write=%llu crtc_read=%llu ppi_read=%llu "
             "ppi_write=%llu psg_drive=%llu gate_array=%llu upper_bank=%llu "
             "asic_read=%llu asic_write=%llu dma_line=%llu "
             "dma_active_line=%llu dma_slot=%llu dma_load=%llu",
             (unsigned long long)counter->total_port_read,
             (unsigned long long)counter->total_port_write,
             (unsigned long long)counter->total_crtc_select,
             (unsigned long long)counter->total_crtc_write,
             (unsigned long long)counter->total_crtc_read,
             (unsigned long long)counter->total_ppi_read,
             (unsigned long long)counter->total_ppi_write,
             (unsigned long long)counter->total_psg_drive,
             (unsigned long long)counter->total_gate_array,
             (unsigned long long)counter->total_upper_bank,
             (unsigned long long)counter->total_asic_read,
             (unsigned long long)counter->total_asic_write,
             (unsigned long long)counter->total_dma_line,
             (unsigned long long)counter->total_dma_active_line,
             (unsigned long long)counter->total_dma_slot,
             (unsigned long long)counter->total_dma_load);
    emit(emit_context, line);

    for (unsigned i = 0; i < GX4000_IO_COUNTER_PORTS; ++i)
        if (counter->port_read[i].count != 0)
            emit_hex_bucket(emit, emit_context, "port read", i,
                            &counter->port_read[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_PORTS; ++i)
        if (counter->port_write[i].count != 0)
            emit_hex_bucket(emit, emit_context, "port write", i,
                            &counter->port_write[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_CRTC_REGISTERS; ++i)
        if (counter->crtc_select[i].count != 0)
            emit_dec_bucket(emit, emit_context, "crtc select", "index", i,
                            &counter->crtc_select[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_CRTC_REGISTERS; ++i)
        if (counter->crtc_write[i].count != 0)
            emit_dec_bucket(emit, emit_context, "crtc write", "index", i,
                            &counter->crtc_write[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_CRTC_READ_SOURCES; ++i)
        if (counter->crtc_read[i].count != 0)
            emit_dec_bucket(emit, emit_context, "crtc read", "index", i,
                            &counter->crtc_read[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_PPI_REGISTERS; ++i)
        if (counter->ppi_read[i].count != 0)
            emit_dec_bucket(emit, emit_context, "ppi read", "index", i,
                            &counter->ppi_read[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_PPI_REGISTERS; ++i)
        if (counter->ppi_write[i].count != 0)
            emit_dec_bucket(emit, emit_context, "ppi write", "index", i,
                            &counter->ppi_write[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_PSG_KINDS; ++i)
        if (counter->psg_drive[i].count != 0)
            emit_dec_bucket(emit, emit_context, "psg drive", "index", i,
                            &counter->psg_drive[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_GATE_KINDS; ++i)
        if (counter->gate_array[i].count != 0)
            emit_dec_bucket(emit, emit_context, "gate array", "index", i,
                            &counter->gate_array[i]);
    if (counter->upper_bank.count != 0)
        emit_upper_bank(emit, emit_context, &counter->upper_bank);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_ASIC_PAGES; ++i)
        if (counter->asic_page_read[i].count != 0)
            emit_dec_bucket(emit, emit_context, "asic page read", "index", i,
                            &counter->asic_page_read[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_ASIC_PAGES; ++i)
        if (counter->asic_page_write[i].count != 0)
            emit_dec_bucket(emit, emit_context, "asic page write", "index", i,
                            &counter->asic_page_write[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_ASIC_REGISTERS; ++i)
        if (counter->asic_register_read[i].count != 0)
            emit_register_bucket(emit, emit_context, "asic register read", i,
                                 &counter->asic_register_read[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_ASIC_REGISTERS; ++i)
        if (counter->asic_register_write[i].count != 0)
            emit_register_bucket(emit, emit_context, "asic register write", i,
                                 &counter->asic_register_write[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_VALUES; ++i)
        if (counter->r3[i].count != 0)
            emit_dec_bucket(emit, emit_context, "value r3", "value", i,
                            &counter->r3[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_VALUES; ++i)
        if (counter->r8[i].count != 0)
            emit_dec_bucket(emit, emit_context, "value r8", "value", i,
                            &counter->r8[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_VALUES; ++i)
        if (counter->r10[i].count != 0)
            emit_dec_bucket(emit, emit_context, "value r10", "value", i,
                            &counter->r10[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_VALUES; ++i)
        if (counter->r11[i].count != 0)
            emit_dec_bucket(emit, emit_context, "value r11", "value", i,
                            &counter->r11[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_AY_REGISTERS; ++i)
        if (counter->ay_select[i].count != 0)
            emit_dec_bucket(emit, emit_context, "ay select", "index", i,
                            &counter->ay_select[i]);
    for (unsigned i = 0; i < GX4000_IO_COUNTER_AY_REGISTERS; ++i)
        if (counter->ay_data[i].count != 0)
            emit_dec_bucket(emit, emit_context, "ay data", "index", i,
                            &counter->ay_data[i]);
    static const char *const dma_names[GX4000_IO_COUNTER_DMA_KINDS] = {
        "line", "active_line", "slot", "load"
    };
    for (unsigned i = 0; i < GX4000_IO_COUNTER_DMA_KINDS; ++i)
        if (counter->dma[i].count != 0)
            emit_dma(emit, emit_context, dma_names[i], &counter->dma[i]);
    emit(emit_context, "IO-COUNTER end");
}

/* Emit the rings oldest to newest. The oldest live entry sits count positions
 * behind the write index; a partially filled ring starts at zero. */
void gx4000_io_counter_ring_report(const gx4000_io_counter *counter,
                                   gx4000_io_counter_emit emit,
                                   void *emit_context)
{
    static const char *const kind_names[GX4000_IO_RING_KINDS] = {
        "port_read", "port_write", "ppi_read", "ppi_write", "crtc_select",
        "crtc_write", "crtc_read", "psg_drive", "gate_array", "upper_bank",
        "asic_read", "asic_write", "dma", "ay"
    };
    const gx4000_pc_ring *pc = &counter->pc_ring;
    const unsigned pc_start =
        (pc->next + GX4000_DIAGNOSTIC_PC_RING - pc->count) %
        GX4000_DIAGNOSTIC_PC_RING;
    for (unsigned i = 0; i < pc->count; ++i) {
        const gx4000_fetch *entry =
            &pc->entry[(pc_start + i) % GX4000_DIAGNOSTIC_PC_RING];
        char line[192];
        snprintf(line, sizeof(line),
                 "IO-COUNTER pc-ring seq=%u address=%04X opcode=%02X "
                 "tick=%llu",
                 i + 1, (unsigned)entry->address, (unsigned)entry->opcode,
                 (unsigned long long)entry->tick);
        emit(emit_context, line);
    }

    const gx4000_io_ring *io = &counter->io_ring;
    const unsigned io_start =
        (io->next + GX4000_DIAGNOSTIC_IO_RING - io->count) %
        GX4000_DIAGNOSTIC_IO_RING;
    for (unsigned i = 0; i < io->count; ++i) {
        const gx4000_io_access *entry =
            &io->entry[(io_start + i) % GX4000_DIAGNOSTIC_IO_RING];
        char line[192];
        snprintf(line, sizeof(line),
                 "IO-COUNTER io-ring seq=%u kind=%s key=%04X value=%02X "
                 "tick=%llu fetch=%u line=%u map=%02X",
                 i + 1, kind_names[entry->kind], (unsigned)entry->key,
                 (unsigned)entry->value, (unsigned long long)entry->tick,
                 entry->fetch, entry->line, (unsigned)entry->map);
        emit(emit_context, line);
    }
}
