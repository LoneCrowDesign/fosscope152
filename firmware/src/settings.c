/* Settings records in two 1 KB flash pages, A at 0x0800F400 and B at
   0x0800F800. Records start on SLOT boundaries and take one or more slots.
   Each save appends a checksummed record with the next sequence number to
   the first erased space after the newest record. When that page is full
   the other page is erased and writing continues there, so a power cut
   during a save or an erase always leaves a valid older record. */
#include "settings.h"
#include "board.h"
#include "flash.h"
#include <stddef.h>

#define PAGE_A        FLASH_SETTINGS_LO
#define PAGE_B        (FLASH_SETTINGS_LO + FLASH_PAGE)
#define SLOT          64u
#define SAVE_DELAY_MS 2000u

/* Older formats are read but never written. Each holds a prefix of
   struct settings, with its checksum straight after. */
#define MAGIC         0x5349u
#define MAGIC_V3      0x5348u   /* up to gen_hz */
#define MAGIC_V2      0x5347u   /* up to meas */
#define MAGIC_V1      0x5346u   /* up to zero */
#define V3_BYTES      offsetof(struct settings, axis_labels)
#define V2_BYTES      offsetof(struct settings, trig_pulse)
#define V1_BYTES      offsetof(struct settings, meas)
#define HEAD          4u        /* magic and seq */

struct record {
    uint16_t magic, seq;
    struct settings s;
    uint16_t check;
};

#define REC_SPAN      ((sizeof(struct record) + SLOT - 1u) / SLOT * SLOT)
_Static_assert(REC_SPAN <= FLASH_PAGE / 4u, "a page should hold several records");
_Static_assert((HEAD + V3_BYTES + 2u + SLOT - 1u) / SLOT * SLOT == REC_SPAN,
               "span() steps over a V3 record as over a current one");
_Static_assert(sizeof(struct record) % 2u == 0, "flash writes halfwords");
_Static_assert(offsetof(struct record, check) == HEAD + ((sizeof(struct settings) + 1u) & ~1u),
               "payload() finds the checksum after the padded settings");

static const struct settings defaults = {
    .range = 6, .timebase = 3, .dc = 1, .vpos = -50, .trig = 16,
    .meas = { 0, 1, 2 },
    .pulse_width = 5,
    .gen_on = 1, .gen_duty = 50, .gen_hz = 1000,
    .axis_labels = 1,
};

struct settings g_settings;

static uint32_t newest;          /* address of the newest record, 0 if none */
static uint16_t newest_seq;
static uint8_t dirty;
static uint32_t changed_at;

/* Bytes of struct settings the record at a holds, or 0 if it is not a
   valid record. */
static unsigned payload(uint32_t a)
{
    const uint8_t *b = (const uint8_t *)a;
    uint16_t magic = (uint16_t)(b[0] | b[1] << 8);
    unsigned n = magic == MAGIC ? sizeof(struct settings)
               : magic == MAGIC_V3 ? V3_BYTES
               : magic == MAGIC_V2 ? V2_BYTES
               : magic == MAGIC_V1 ? V1_BYTES : 0;
    if (!n || a + HEAD + n + 2u > PAGE_B + FLASH_PAGE)
        return 0;
    /* Each format padded its settings to an even length. */
    unsigned at = HEAD + ((n + 1u) & ~1u);
    if ((uint16_t)(b[at] | b[at + 1] << 8) != crc16(b, at))
        return 0;
    return n;
}

static uint32_t span(uint32_t a)
{
    uint16_t magic = ((const struct record *)a)->magic;
    return magic == MAGIC || magic == MAGIC_V3 ? REC_SPAN : SLOT;
}

static int erased(uint32_t addr, unsigned n)
{
    for (unsigned i = 0; i < n; i += 4)
        if (*(const uint32_t *)(addr + i) != 0xFFFFFFFFu)
            return 0;
    return 1;
}

int settings_load(void)
{
    newest = 0;
    for (uint32_t a = PAGE_A; a < PAGE_B + FLASH_PAGE; a += SLOT) {
        const struct record *r = (const struct record *)a;
        if (payload(a) && (!newest || (int16_t)(r->seq - newest_seq) > 0)) {
            newest = a;
            newest_seq = r->seq;
        }
    }
    g_settings = defaults;
    if (newest) {
        unsigned n = payload(newest);
        for (unsigned i = 0; i < n; i++)
            ((uint8_t *)&g_settings)[i] = ((const uint8_t *)newest)[HEAD + i];
    }
    return newest != 0;
}

/* First erased space for a record after the newest one in its page, else 0. */
static uint32_t next_slot(void)
{
    uint32_t page = newest ? newest & ~(FLASH_PAGE - 1u) : PAGE_A;
    for (uint32_t a = newest ? newest + span(newest) : page; a + REC_SPAN <= page + FLASH_PAGE; a += SLOT)
        if (erased(a, REC_SPAN))
            return a;
    return 0;
}

int settings_save(void)
{
    struct record r = { .magic = MAGIC, .seq = (uint16_t)(newest_seq + 1u), .s = g_settings };
    r.check = crc16((const uint8_t *)&r, offsetof(struct record, check));

    uint32_t at = next_slot();
    if (!at) {
        uint32_t page = newest ? newest & ~(FLASH_PAGE - 1u) : PAGE_A;
        at = page == PAGE_A ? PAGE_B : PAGE_A;
        if (flash_erase_page(at) != 0)
            return -1;
    }
    if (flash_write(at, &r, sizeof r) != 0)
        return -1;
    newest = at;
    newest_seq = r.seq;
    dirty = 0;
    return 0;
}

void settings_changed(void)
{
    dirty = 1;
    changed_at = g_ms;
}

int settings_pending(void)
{
    return dirty;
}

void settings_poll(void)
{
    /* A failed save waits out the delay again before the next try. */
    if (dirty && g_ms - changed_at >= SAVE_DELAY_MS && settings_save() != 0)
        changed_at = g_ms;
}
