/* Host tests only. The included file is an unchanged copy of the real module.
 * Resetting its two RAM globals below models a reboot while retaining NOR data.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <stdarg.h>
#include "history_store_actual.c"

#define BASE 0x20000U
#define SECTOR_BYTES 4096U
#define SLOT_COUNT 816U
#define SLOTS_PER_SECTOR 204U
#define RECORD_BYTES 20U
#define MEDIA_BYTES (4U * SECTOR_BYTES)

static unsigned checks;
#define CHECK(expr) do { checks++; if (!(expr)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); \
} } while (0)

static uint8_t media[MEDIA_BYTES];
static unsigned reads, writes, erases;
static unsigned sector_erases[4];
static bool fail_read, fail_write, partial_write, fail_readback;
static bool fail_erase, partial_erase, cut_after_erase, silent_erase_failure;
static jmp_buf power_cut;
static char diagnostics[4096];
static size_t diagnostic_length;

bool Printf(const char *fmt, ...)
{
    size_t available = sizeof(diagnostics) - diagnostic_length;
    va_list args;
    va_start(args, fmt);
    int length = vsnprintf(diagnostics + diagnostic_length, available, fmt, args);
    va_end(args);
    if (length < 0) return false;
    diagnostic_length += (size_t)length < available ? (size_t)length : available - 1U;
    return (size_t)length < available;
}

static size_t offset_of(uint32_t addr, size_t len)
{
    CHECK(addr >= BASE);
    CHECK(addr < BASE + MEDIA_BYTES);
    CHECK(len <= BASE + MEDIA_BYTES - addr);
    return (size_t)(addr - BASE);
}

bool Bsp_Flash_Read(uint32_t addr, uint8_t *buf, uint16_t len)
{
    size_t off = offset_of(addr, len);
    CHECK(buf != NULL && len >= 1 && len <= 256);
    reads++;
    if (fail_read) { fail_read = false; return false; }
    memcpy(buf, media + off, len);
    return true;
}

bool Bsp_Flash_EraseSector(uint32_t addr)
{
    size_t off = offset_of(addr, SECTOR_BYTES);
    CHECK(addr % SECTOR_BYTES == 0);
    erases++;
    sector_erases[off / SECTOR_BYTES]++;
    if (fail_erase) { fail_erase = false; return false; }
    if (partial_erase) {
        partial_erase = false;
        memset(media + off, 0xFF, SECTOR_BYTES / 2);
        return false;
    }
    if (silent_erase_failure) { silent_erase_failure = false; return true; }
    memset(media + off, 0xFF, SECTOR_BYTES);
    if (cut_after_erase) { cut_after_erase = false; longjmp(power_cut, 1); }
    return true;
}

bool Bsp_Flash_Write(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    size_t off = offset_of(addr, len);
    CHECK(buf != NULL && len != 0);
    writes++;
    if (fail_write) { fail_write = false; return false; }
    size_t programmed = partial_write ? 9U : len;
    CHECK(programmed <= len);
    for (size_t i = 0; i < programmed; i++) {
        CHECK((media[off + i] & buf[i]) == buf[i]); /* NOR: no 0-to-1 writes. */
        media[off + i] &= buf[i];
    }
    if (partial_write) { partial_write = false; return false; }
    if (fail_readback) { fail_readback = false; fail_read = true; }
    return true;
}

static void reset_ram(void)
{
    next_index = HISTORY_TOTAL_RECORDS + 1U;
    next_record_seq = 0;
}

static void fresh(void)
{
    memset(media, 0xFF, sizeof(media));
    memset(sector_erases, 0, sizeof(sector_erases));
    reads = writes = erases = 0;
    fail_read = fail_write = partial_write = fail_readback = false;
    fail_erase = partial_erase = cut_after_erase = false;
    silent_erase_failure = false;
    diagnostics[0] = '\0';
    diagnostic_length = 0;
    reset_ram();
}

static void boot(void)
{
    unsigned before_erases = erases, before_writes = writes;
    reset_ram();
    CHECK(History_Store_Init());
    CHECK(erases == before_erases && writes == before_writes);
}

static history_sample_t sample_for(uint32_t tag)
{
    history_sample_t s = {0};
    s.received_at_ms = 0x12340000U + tag * 17U;
    s.sample_seq = (uint16_t)(0x4000U + tag);
    s.humi = (uint16_t)(tag % 1001U);
    s.temp = (int16_t)((int32_t)(tag % 1000U) - 500);
    return s;
}

static void same_sample(const history_sample_t *actual, const history_sample_t *expected)
{
    CHECK(actual->received_at_ms == expected->received_at_ms);
    CHECK(actual->sample_seq == expected->sample_seq);
    CHECK(actual->humi == expected->humi);
    CHECK(actual->temp == expected->temp);
}

static void append_range(uint32_t start, uint32_t end)
{
    for (uint32_t n = start; n < end; n++) {
        history_sample_t s = sample_for(n);
        CHECK(History_Store_Append(&s));
    }
}

/* Separate layout calculation: do not use the implementation's address helper. */
static size_t slot_offset(unsigned index)
{
    return (index / SLOTS_PER_SECTOR) * SECTOR_BYTES
           + (index % SLOTS_PER_SECTOR) * RECORD_BYTES;
}

static void expect_latest(uint16_t capacity, uint16_t expected_count, uint32_t newest)
{
    struct {
        uint32_t before;
        history_record_t records[SLOT_COUNT];
        uint32_t after;
    } out;
    memset(&out, 0xA5, sizeof(out));
    CHECK(capacity <= SLOT_COUNT);
    unsigned old_writes = writes, old_erases = erases;
    uint16_t count = History_Store_GetLatest(out.records, capacity);
    CHECK(count == expected_count);
    CHECK(out.before == 0xA5A5A5A5U && out.after == 0xA5A5A5A5U);
    CHECK(writes == old_writes && erases == old_erases);
    for (uint16_t i = 0; i < count; i++) {
        history_sample_t expected = sample_for(newest - i);
        CHECK(out.records[i].record_seq == newest - i);
        same_sample(&out.records[i].sample, &expected);
    }
    /* Includes unused capacity: the function must write only returned records. */
    const uint8_t *unused = (const uint8_t *)&out.records[count];
    size_t unused_size = (SLOT_COUNT - count) * sizeof(history_record_t);
    for (size_t i = 0; i < unused_size; i++) CHECK(unused[i] == 0xA5);
}

static void uninitialized_and_invalid_arguments(void)
{
    fresh();
    history_sample_t s = sample_for(0), output;
    history_record_t record;
    uint32_t seq;
    CHECK(!History_Store_Append(&s));
    CHECK(History_Store_GetLatest(&record, 1) == 0);
    CHECK(reads == 0 && writes == 0 && erases == 0);
    boot();
    unsigned before = reads;
    CHECK(!History_Store_Append(NULL));
    s.humi = 1001;
    CHECK(!History_Store_Append(&s)); /* No erase even at the first slot. */
    CHECK(History_Store_GetLatest(NULL, 5) == 0);
    CHECK(History_Store_GetLatest(&record, 0) == 0);
    CHECK(!History_Store_Read(SLOT_COUNT, &seq, &output));
    CHECK(!History_Store_Read(0, NULL, &output));
    CHECK(!History_Store_Read(0, &seq, NULL));
    CHECK(!History_Store_Write(SLOT_COUNT, 0, &s));
    CHECK(!History_Store_Write(0, 0, NULL));
    CHECK(reads == before && writes == 0 && erases == 0);
}

static void empty_flash(void)
{
    fresh(); boot();
    expect_latest(5, 0, 0);
    append_range(0, 1);
    expect_latest(5, 1, 0);
    CHECK(erases == 1 && sector_erases[0] == 1);
}

static void wire_format_and_sector_padding(void)
{
    fresh();
    history_sample_t s = {0};
    s.received_at_ms = 0x12345678U;
    s.sample_seq = 0x1234;
    s.humi = 666;
    s.temp = -125;
    /* Golden bytes include the explicitly chosen high-byte-first CRC E1 C8. */
    const uint8_t expected[20] = {
        0x48,0x31,0x01,0x01,0xEF,0xCD,0xAB,0x89,0x78,0x56,
        0x34,0x12,0x34,0x12,0x9A,0x02,0x83,0xFF,0xE1,0xC8
    };
    const unsigned indices[] = {12, 13, 203, 204, 407, 408, 611, 612, 815};
    for (size_t n = 0; n < sizeof(indices) / sizeof(indices[0]); n++) {
        CHECK(History_Store_Write((uint16_t)indices[n], 0x89ABCDEFU, &s));
        CHECK(memcmp(media + slot_offset(indices[n]), expected, 20) == 0);
        history_sample_t decoded;
        uint32_t seq = 0;
        CHECK(History_Store_Read((uint16_t)indices[n], &seq, &decoded));
        CHECK(seq == 0x89ABCDEFU);
        same_sample(&decoded, &s);
    }
    CHECK(!History_Store_Write(203, 0, &s)); /* Occupied slot cannot be reused. */
    for (unsigned sector = 0; sector < 4; sector++)
        for (unsigned j = 4080; j < 4096; j++)
            CHECK(media[sector * SECTOR_BYTES + j] == 0xFF);
}

static void latest_count_and_buffer_bounds(void)
{
    fresh(); boot(); append_range(0, 3);
    expect_latest(5, 3, 2);
    expect_latest(1, 1, 2);
    append_range(3, 700);
    expect_latest(300, 300, 699);
    expect_latest(SLOT_COUNT, 700, 699);
}

static void record_sequence_above_65535(void)
{
    fresh();
    history_sample_t s = sample_for(42);
    CHECK(History_Store_Write(0, 0x12345678U, &s));
    boot();
    history_record_t r[2];
    CHECK(History_Store_GetLatest(r, 2) == 1);
    CHECK(r[0].record_seq == 0x12345678U);
    same_sample(&r[0].sample, &s);
    CHECK(History_Store_Append(&s));
    CHECK(History_Store_GetLatest(r, 2) == 2);
    CHECK(r[0].record_seq == 0x12345679U);
    CHECK(r[1].record_seq == 0x12345678U);
}

static void multiple_wraps_and_restarts(void)
{
    fresh(); boot();
    const unsigned checkpoints[] = {1,203,204,205,815,816,817,820,1020,1021,1632,2448,2500};
    unsigned previous = 0;
    for (size_t n = 0; n < sizeof(checkpoints) / sizeof(checkpoints[0]); n++) {
        unsigned total = checkpoints[n];
        append_range(previous, total);
        uint16_t retained = (uint16_t)(total <= SLOT_COUNT ? total
                                  : 612U + ((total - 1U) % SLOTS_PER_SECTOR) + 1U);
        expect_latest(SLOT_COUNT, retained, total - 1U);
        boot();
        expect_latest(SLOT_COUNT, retained, total - 1U);
        previous = total;
    }
    CHECK(erases == (2500U + 203U) / 204U);
}

static void corrupt_record_skipped(void)
{
    fresh(); boot(); append_range(0, 8);
    media[slot_offset(7) + 19] ^= 1; /* Latest record is corrupt. */
    boot();
    expect_latest(5, 5, 6);
    history_sample_t s = sample_for(99), decoded;
    uint32_t seq;
    CHECK(History_Store_Append(&s));
    CHECK(History_Store_Read(8, &seq, &decoded)); /* Skip occupied bad slot 7. */
    CHECK(seq == 7);
    same_sample(&decoded, &s);
}

static void partial_write_then_restart(void)
{
    fresh(); boot(); append_range(0, 6);
    history_sample_t s = sample_for(6), decoded;
    uint32_t seq;
    partial_write = true;
    CHECK(!History_Store_Append(&s));
    CHECK(!History_Store_Read(6, &seq, &decoded));
    boot();
    expect_latest(5, 5, 5);
    CHECK(History_Store_Append(&s));
    CHECK(History_Store_Read(7, &seq, &decoded));
    CHECK(seq == 6);
    same_sample(&decoded, &s);
    expect_latest(5, 5, 6);
}

static void write_failure_consumes_slot(void)
{
    fresh(); boot(); append_range(0, 6);
    history_sample_t s = sample_for(6), decoded;
    uint32_t seq;
    fail_write = true;
    CHECK(!History_Store_Append(&s));
    s = sample_for(7);
    CHECK(History_Store_Append(&s));
    CHECK(!History_Store_Read(6, &seq, &decoded));
    CHECK(History_Store_Read(7, &seq, &decoded));
    CHECK(seq == 7);
    boot();
    history_record_t out[3];
    CHECK(History_Store_GetLatest(out, 3) == 3);
    CHECK(out[0].record_seq == 7 && out[1].record_seq == 5 && out[2].record_seq == 4);
}

static void readback_failure_then_restart(void)
{
    fresh(); boot(); append_range(0, 6);
    history_sample_t s = sample_for(6);
    fail_readback = true;
    CHECK(!History_Store_Append(&s)); /* Data exists, verification read failed. */
    boot();
    expect_latest(5, 5, 6);
    append_range(7, 8);
    expect_latest(5, 5, 7);
}

static void erase_failure_then_retry(void)
{
    fresh(); boot(); append_range(0, SLOT_COUNT);
    history_sample_t s = sample_for(816);
    fail_erase = true;
    CHECK(!History_Store_Append(&s));
    expect_latest(SLOT_COUNT, SLOT_COUNT, 815);
    CHECK(History_Store_Append(&s));
    expect_latest(SLOT_COUNT, 613, 816);
    CHECK(sector_erases[0] == 3); /* Initial use, failed erase, retry. */
}

static void partial_erase_then_restart(void)
{
    fresh(); boot(); append_range(0, SLOT_COUNT);
    history_sample_t s = sample_for(816);
    partial_erase = true;
    CHECK(!History_Store_Append(&s));
    boot();
    expect_latest(5, 5, 815);
    CHECK(History_Store_Append(&s));
    boot();
    expect_latest(SLOT_COUNT, 613, 816);
}

static void power_cut_after_erase(void)
{
    fresh(); boot(); append_range(0, SLOT_COUNT);
    cut_after_erase = true;
    if (setjmp(power_cut) == 0) {
        history_sample_t s = sample_for(816);
        (void)History_Store_Append(&s);
        CHECK(false); /* Erase callback must cut execution before programming. */
    }
    boot();
    expect_latest(SLOT_COUNT, 612, 815);
    append_range(816, 817);
    expect_latest(SLOT_COUNT, 613, 816);
}

static void init_read_failure_blocks_append(void)
{
    fresh(); boot(); append_range(0, 3);
    fail_read = true;
    CHECK(!History_Store_Init());
    CHECK(strstr(diagnostics, "history scan read failed slot=0 addr=0x00020000") != NULL);
    history_sample_t s = sample_for(3);
    unsigned before = erases;
    CHECK(!History_Store_Append(&s));
    CHECK(erases == before);
    boot();
    expect_latest(5, 3, 2);
}

static void only_invalid_records(void)
{
    fresh();
    media[slot_offset(0)] = 0;
    CHECK(!History_Store_Init());
    CHECK(strstr(diagnostics, "valid=0 bad_header=1 bad_crc=0 bad_humi=0") != NULL);
    CHECK(strstr(diagnostics, "history no valid records; first addr=0x00020000") != NULL);
    history_sample_t s = sample_for(0);
    history_record_t out;
    CHECK(!History_Store_Append(&s));
    CHECK(History_Store_GetLatest(&out, 1) == 0);
    CHECK(erases == 0 && writes == 0);
    /* Same documented policy when the very first record is partly programmed. */
    fresh(); boot();
    partial_write = true;
    CHECK(!History_Store_Append(&s));
    reset_ram();
    CHECK(!History_Store_Init());
    CHECK(strstr(diagnostics, "valid=0 bad_header=0 bad_crc=1 bad_humi=0") != NULL);
    CHECK(!History_Store_Append(&s));
}

static void format_recovers_foreign_data(void)
{
    fresh();
    /* Reproduce the board report: every slot contains an unrelated header. */
    const uint8_t first_record[20] = {
        0xA0,0x63,0x0A,0x06,0x3A,0x62,0xB6,0xA3,0x42,0xF6,
        0x9C,0xF6,0xDD,0x2E,0xFE,0x6C,0xC3,0x13,0x88,0x69
    };
    memset(media, 0xA5, sizeof(media)); /* Include sector padding in verification. */
    for (unsigned i = 0; i < SLOT_COUNT; i++)
        memcpy(media + slot_offset(i), first_record, sizeof(first_record));
    CHECK(!History_Store_Init());
    CHECK(strstr(diagnostics, "valid=0 bad_header=816 bad_crc=0 bad_humi=0") != NULL);
    CHECK(erases == 0 && writes == 0); /* Startup must not clear unknown data. */
    CHECK(History_Store_Format());
    CHECK(erases == 4 && writes == 0);
    for (unsigned i = 0; i < 4; i++) CHECK(sector_erases[i] == 1);
    for (unsigned i = 0; i < sizeof(media); i++) CHECK(media[i] == 0xFF);
    expect_latest(8, 0, 0);
    append_range(0, 3);
    boot();
    expect_latest(8, 3, 2);
}

static void format_failures_block_append(void)
{
    history_sample_t s = sample_for(0);
    for (unsigned fault = 0; fault < 4; fault++) {
        fresh(); boot(); append_range(0, 3);
        if (fault == 0) fail_erase = true;
        else if (fault == 1) partial_erase = true;
        else if (fault == 2) fail_read = true;
        else silent_erase_failure = true;
        CHECK(!History_Store_Format());
        unsigned before_erases = erases, before_writes = writes;
        CHECK(!History_Store_Append(&s));
        CHECK(erases == before_erases && writes == before_writes);
        if (fault == 3)
            CHECK(strstr(diagnostics, "history format verify failed") != NULL);
        CHECK(History_Store_Format()); /* A later explicit request may retry. */
        CHECK(History_Store_Append(&s));
        boot();
        expect_latest(8, 1, 0);
    }
}

static void query_read_failure_current_behavior(void)
{
    fresh(); boot(); append_range(0, 6);
    fail_read = true;
    history_record_t out[2];
    CHECK(History_Store_GetLatest(out, 2) == 2);
    CHECK(out[0].record_seq == 4 && out[1].record_seq == 3);
    /* Current bool Read API treats IO failure like an invalid record. */
    expect_latest(5, 5, 5);
}

int main(int argc, char **argv)
{
    struct test_case { const char *name; void (*run)(void); };
    const struct test_case cases[] = {
#define CASE(name) {#name, name}
        CASE(uninitialized_and_invalid_arguments),
        CASE(empty_flash),
        CASE(wire_format_and_sector_padding),
        CASE(latest_count_and_buffer_bounds),
        CASE(record_sequence_above_65535),
        CASE(multiple_wraps_and_restarts),
        CASE(corrupt_record_skipped),
        CASE(partial_write_then_restart),
        CASE(write_failure_consumes_slot),
        CASE(readback_failure_then_restart),
        CASE(erase_failure_then_retry),
        CASE(partial_erase_then_restart),
        CASE(power_cut_after_erase),
        CASE(init_read_failure_blocks_append),
        CASE(only_invalid_records),
        CASE(format_recovers_foreign_data),
        CASE(format_failures_block_append),
        CASE(query_read_failure_current_behavior)
#undef CASE
    };
    CHECK(argc == 2);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (strcmp(argv[1], cases[i].name) == 0) {
            cases[i].run();
            printf("PASS %s (%u assertions)\n", cases[i].name, checks);
            return 0;
        }
    }
    fprintf(stderr, "Unknown case: %s\n", argv[1]);
    return 2;
}
