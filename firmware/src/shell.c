/* Line-based command shell on the USB serial port. Each reply ends with a
   line holding "ok" or "err <reason>", which tools/scope.py waits for.
   "help" lists the commands. */
#include "shell.h"
#include "acq.h"
#include "board.h"
#include "fmt.h"
#include "gen.h"
#include "lcd.h"
#include "menu.h"
#include "scope.h"
#include "settings.h"
#include "usb.h"
#include "version.h"

#define LINE_MAX  96
#define MAX_ARGS  4
#define PEEK_MAX  64u

#define APP_BASE    0x08003C00u
#define APP_SP_HIGH (APP_BASE + 2u)   /* the only flash address the shell writes */

static char line[LINE_MAX];
static unsigned line_len;
static uint8_t line_overflow;
static uint8_t streaming, screen_now;

static void out(const char *s)
{
    unsigned n = 0;
    while (s[n]) n++;
    usb_write(s, n);
}

static void outln(const char *s)
{
    out(s);
    out("\r\n");
}

static int parse_u32(const char *s, uint32_t *v)
{
    uint32_t r = 0;
    unsigned base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    }
    if (!*s)
        return 0;
    for (; *s; s++) {
        unsigned d;
        if (*s >= '0' && *s <= '9') d = (unsigned)(*s - '0');
        else if (base == 16 && *s >= 'a' && *s <= 'f') d = (unsigned)(*s - 'a' + 10);
        else if (base == 16 && *s >= 'A' && *s <= 'F') d = (unsigned)(*s - 'A' + 10);
        else return 0;
        r = r * base + d;
    }
    *v = r;
    return 1;
}

static int in_range(uint32_t a, uint32_t lo, uint32_t hi) { return a >= lo && a <= hi; }

/* Reads stay inside mapped regions, since a stray address bus-faults. */
static int peek_ok(uint32_t a)
{
    return in_range(a, 0x08000000u, 0x0800FFFCu)
        || in_range(a, 0x1FFFF000u, 0x1FFFF80Cu)
        || in_range(a, 0x20000000u, 0x20004FFCu)
        || in_range(a, 0x40000000u, 0x40023FFCu)
        || in_range(a, 0xE000E000u, 0xE000EFFCu);
}

/* Writes never reach flash or the flash controller, so no command can
   erase or program the bootloader. */
static int poke_ok(uint32_t a)
{
    if (in_range(a, 0x40022000u, 0x400223FCu))
        return 0;
    return in_range(a, 0x20000000u, 0x20004FFCu)
        || in_range(a, 0x40000000u, 0x40023FFCu)
        || in_range(a, 0xE000E000u, 0xE000EFFCu);
}

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return !*a && !*b;
}

static void kv(const char *key, uint32_t v)
{
    char buf[32], *p = fmt_s(buf, key);
    *p++ = ' ';
    fmt_u(p, v);
    outln(buf);
}

static const char *cmd_help(int argc, char **argv)
{
    (void)argc; (void)argv;
    outln("adc <ch> [n]          raw ADC average of n reads, n <= 4096");
    outln("afe <relay> <mux> <dc>  front end, mux 0..7, dc 1 = DC");
    outln("boot                  reset into the stock bootloader's upgrade mode");
    outln("cal <0|1>             stop the generator, CAL terminal low or high");
    outln("cap <rate_hz> [n]     timer-paced capture of the input, n <= 2048");
    outln("dump [n]              n back-to-back raw reads of the input, n <= 2048");
    outln("gen <hz> [duty%]      square wave on CAL, hz 0 stops it");
    outln("key <button> [ms]     press up, down, left, right, ok, mode, auto or run");
    outln("peek <addr> [words]   read 32-bit words, words <= 64");
    outln("poke <addr> <value>   write one 32-bit word to RAM or a peripheral");
    outln("set <name> <value>    a trace screen setting, an unknown name lists them,");
    outln("                      or the generator's freq, duty or out, which prints all three");
    outln("shot                  the screen as binary RGB565, see scope.py shot");
    outln("spew <kbytes>         send filler to measure throughput");
    outln("stat                  clock, supplies, buttons and USB counters");
    outln("stream <0|1>          send screen changes and trace frames, see web/");
    outln("ver                   firmware version");
    outln("zerocal [show]        measure and save each range's zero, probe shorted");
    return 0;
}

static const char *cmd_stat(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct usb_stats u;
    usb_get_stats(&u);
    kv("sysclk_mhz", g_sysclk_hz / 1000000u);
    kv("hse", (uint32_t)g_clock_from_hse);
    kv("uptime_ms", g_ms);
    uint32_t vbat_raw = adc_read_avg(ADC_CH_VBAT, 16);
    uint32_t vdda = adc_vdda_mv();
    kv("vdda_mv", vdda);
    kv("vbat_mv", vbat_raw * vdda * 2u / 4095u);
    kv("buttons", buttons_raw());
    kv("usb_resets", u.resets);
    kv("usb_setups", u.setups);
    kv("usb_errors", u.errors);
    kv("usb_tx_dropped", u.tx_dropped);
    return 0;
}

static const char *cmd_adc(int argc, char **argv)
{
    uint32_t ch, n = 1;
    if (argc < 2 || !parse_u32(argv[1], &ch) || ch > 17)
        return "usage adc <ch 0..17> [n]";
    if (argc > 2 && (!parse_u32(argv[2], &n) || n == 0 || n > 4096))
        return "n must be 1..4096";
    uint32_t sum = 0;
    for (uint32_t i = 0; i < n; i++)
        sum += adc_read(ch);
    char buf[32], *p = fmt_s(buf, "sum ");
    p = fmt_u(p, sum);
    p = fmt_s(p, " n ");
    fmt_u(p, n);
    outln(buf);
    return 0;
}

static const char *cmd_afe(int argc, char **argv)
{
    uint32_t relay, mux, dc;
    if (argc < 4 || !parse_u32(argv[1], &relay) || !parse_u32(argv[2], &mux)
        || !parse_u32(argv[3], &dc) || relay > 1 || mux > 7 || dc > 1)
        return "usage afe <0|1> <0..7> <0|1>";
    afe_select(relay, mux, dc);
    return 0;
}

static const char *cmd_cal(int argc, char **argv)
{
    uint32_t v;
    if (argc < 2 || !parse_u32(argv[1], &v) || v > 1)
        return "usage cal <0|1>";
    gen_set(0, 0);
    if (v) gpio_set(GPIOA, PIN_GEN);
    else   gpio_clr(GPIOA, PIN_GEN);
    return 0;
}

static void print_samples(uint32_t n)
{
    char buf[16 * 6 + 4];
    for (uint32_t i = 0; i < n; i += 16) {
        char *p = buf;
        for (uint32_t j = i; j < n && j < i + 16; j++) {
            if (j != i) *p++ = ' ';
            p = fmt_u(p, acq_buf[j]);
        }
        outln(buf);
    }
}

static const char *cmd_dump(int argc, char **argv)
{
    uint32_t n = 256;
    if (argc > 1 && (!parse_u32(argv[1], &n) || n == 0 || n > ACQ_MAX))
        return "n must be 1..2048";
    uint32_t t0 = micros();
    for (uint32_t i = 0; i < n; i++)
        acq_buf[i] = adc_read(ADC_CH_INPUT);
    uint32_t t1 = micros();
    kv("elapsed_us", t1 - t0);
    print_samples(n);
    return 0;
}

static const char *cmd_cap(int argc, char **argv)
{
    uint32_t rate, n = 1024;
    if (argc < 2 || !parse_u32(argv[1], &rate) || rate == 0)
        return "usage cap <rate_hz> [n]";
    if (argc > 2 && (!parse_u32(argv[2], &n) || n == 0 || n > ACQ_MAX))
        return "n must be 1..2048";
    struct acq_info info;
    if (acq_capture(rate, n, &info) != 0)
        return "capture timed out";
    kv("timer_hz", info.timer_hz);
    kv("ticks", info.ticks);
    kv("rate_hz", info.timer_hz / info.ticks);
    kv("sample_half_cycles", info.sample_cycles2);
    kv("elapsed_us", info.elapsed_us);
    print_samples(n);
    return 0;
}

static const char *cmd_gen(int argc, char **argv)
{
    uint32_t hz, duty = 50;
    if (argc < 2 || !parse_u32(argv[1], &hz))
        return "usage gen <hz> [duty%]";
    if (argc > 2 && (!parse_u32(argv[2], &duty) || duty > 100))
        return "duty must be 0..100";
    kv("actual_mhz", gen_set(hz, duty));
    return 0;
}

static void zero_line(unsigned dc, unsigned r, unsigned counts)
{
    char buf[24], *p = fmt_s(buf, dc ? "dc " : "ac ");
    p = fmt_u(p, r);
    *p++ = ' ';
    fmt_u(p, counts);
    outln(buf);
}

static const char *cmd_zerocal(int argc, char **argv)
{
    int show = argc > 1 && argv[1][0] == 's';
    const char *err = 0;
    if (show) {
        for (unsigned pass = 0; pass < 2; pass++)
            for (unsigned r = 0; r < SET_RANGES; r++)
                zero_line(pass == 0, r, g_settings.zero[pass == 0][r]);
    } else {
        err = zero_calibrate(zero_line);
        scope_reselect();
        if (screen_now <= 1)        /* the screens the generator runs on */
            gen_restore();
    }
    return err;
}

static const char *cmd_peek(int argc, char **argv)
{
    uint32_t a, words = 1;
    if (argc < 2 || !parse_u32(argv[1], &a) || (a & 3u))
        return "usage peek <word-aligned addr> [words]";
    if (argc > 2 && (!parse_u32(argv[2], &words) || words == 0 || words > PEEK_MAX))
        return "words must be 1..64";
    if (!peek_ok(a) || !peek_ok(a + 4u * (words - 1u)))
        return "address outside readable regions";
    char buf[16 + 4 * 11], *p;
    for (uint32_t i = 0; i < words; i += 4) {
        p = fmt_hex(buf, a + 4u * i);
        for (uint32_t j = i; j < words && j < i + 4; j++) {
            *p++ = ' ';
            p = fmt_hex(p, *(volatile uint32_t *)(a + 4u * j));
        }
        outln(buf);
    }
    return 0;
}

static const char *cmd_poke(int argc, char **argv)
{
    uint32_t a, v;
    if (argc < 3 || !parse_u32(argv[1], &a) || !parse_u32(argv[2], &v) || (a & 3u))
        return "usage poke <word-aligned addr> <value>";
    if (!poke_ok(a))
        return "address not writable from the shell";
    *(volatile uint32_t *)a = v;
    return 0;
}

/* Sends the screen as a "shot <w> <h> <bytes>" line, then the pixels as
   RGB565 little-endian, row by row from the top left. */
static const char *cmd_shot(int argc, char **argv)
{
    (void)argc; (void)argv;
    static uint16_t row[LCD_W];
    char buf[40], *p = fmt_s(buf, "shot ");
    p = fmt_u(fmt_s(fmt_u(p, LCD_W), " "), LCD_H);
    fmt_u(fmt_s(p, " "), LCD_W * LCD_H * 2u);
    outln(buf);
    for (int y = 0; y < LCD_H; y++) {
        lcd_read_row(y, row);
        usb_write(row, sizeof row);
    }
    return 0;
}

static const char *cmd_spew(int argc, char **argv)
{
    uint32_t kb;
    if (argc < 2 || !parse_u32(argv[1], &kb) || kb == 0 || kb > 10240)
        return "usage spew <kbytes 1..10240>";
    static const char row[64] =
        "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ\r\n";
    uint32_t t0 = micros();
    for (uint32_t i = 0; i < kb * 16u; i++)
        usb_write(row, sizeof row);
    uint32_t t1 = micros();
    kv("spew_us", t1 - t0);
    return 0;
}

/* Clears the upper half of the application's initial stack pointer and
   resets. The bootloader rejects 0x00005000 as a stack pointer and stays in
   upgrade mode, and its next write rewrites this page. Programming can only
   clear bits, so the word ends up either unchanged or rejected. */
static const char *cmd_boot(int argc, char **argv)
{
    (void)argc; (void)argv;
    volatile uint32_t *sp = (volatile uint32_t *)APP_BASE;

    if ((*sp & 0x2FFE0000u) == 0x20000000u) {
        if (FLASH->CR & FLASH_CR_LOCK) {
            FLASH->KEYR = FLASH_KEY1;
            FLASH->KEYR = FLASH_KEY2;
        }
        while (FLASH->SR & FLASH_SR_BSY) { }
        FLASH->SR = FLASH_SR_EOP | FLASH_SR_PGERR | FLASH_SR_WRPRTERR;
        FLASH->CR |= FLASH_CR_PG;
        *(volatile uint16_t *)APP_SP_HIGH = 0;
        while (FLASH->SR & FLASH_SR_BSY) { }
        FLASH->CR &= ~FLASH_CR_PG;
        FLASH->CR |= FLASH_CR_LOCK;
        (void)*(volatile uint32_t *)(APP_BASE ^ 0x100u);   /* read elsewhere first so the check sees flash */
        if ((*sp & 0x2FFE0000u) == 0x20000000u) {
            char buf[48], *p = fmt_s(buf, "flash write refused, FLASH_SR ");
            fmt_hex(p, FLASH->SR);
            outln(buf);
            return "still bootable, nothing changed";
        }
    }

    outln("ok");
    delay_ms(100);                  /* let the reply reach the host */
    __asm volatile("cpsid i");
    SCB_AIRCR = 0x05FA0004u;        /* SYSRESETREQ */
    for (;;) { }
}

static void send_screen(void);

static const char *cmd_key(int argc, char **argv)
{
    static const char *const names[] = {
        [BTN_UP] = "up", [BTN_DOWN] = "down", [BTN_LEFT] = "left", [BTN_RIGHT] = "right",
        [BTN_OK] = "ok", [BTN_MODE] = "mode", [BTN_AUTO] = "auto", [BTN_RUN] = "run",
    };
    uint32_t ms = 50;
    if (argc > 2 && (!parse_u32(argv[2], &ms) || ms == 0 || ms > 5000))
        return "ms must be 1..5000";
    for (unsigned b = 0; argc > 1 && b < sizeof names / sizeof names[0]; b++) {
        const char *a = names[b], *s = argv[1];
        while (*a && *a == *s) { a++; s++; }
        if (!*a && !*s) {
            buttons_virtual(1u << b, ms);
            return 0;
        }
    }
    return "usage key <up|down|left|right|ok|mode|auto|run> [ms]";
}

static const char *cmd_set(int argc, char **argv)
{
    uint32_t v;
    int neg = argc > 2 && argv[2][0] == '-';
    if (argc < 3 || !parse_u32(argv[2] + neg, &v) || v > 10000000u)
        return "usage set <name> <value>";
    const char *n = argv[1];
    if (streq(n, "freq") || streq(n, "duty") || streq(n, "out")) {
        if (screen_now > 1)
            return "show the trace or generator screen first";
        const char *err = neg ? "value out of range" : gen_put(n, v, screen_now == 1);
        if (err)
            return err;
        const struct settings *g = &g_settings;
        kv("freq", g->gen_hz);
        kv("duty", g->gen_duty);
        kv("out", g->gen_on);
        kv("actual_mhz", gen_actual_mhz());
        return 0;
    }
    if (screen_now != 0)
        return "show the trace screen first";
    return scope_set(n, neg ? -(int32_t)v : (int32_t)v);
}

static const char *cmd_stream(int argc, char **argv)
{
    uint32_t on;
    if (argc < 2 || !parse_u32(argv[1], &on) || on > 1)
        return "usage stream <0|1>";
    streaming = (uint8_t)on;
    if (on)
        send_screen();
    return 0;
}

int shell_streaming(void)
{
    return streaming;
}

/* A frame goes out whole or not at all. usb_write drops the rest of a write
   the host stops reading, and a part frame would leave the host reading the
   next frame's bytes as this one's. */
void shell_frame(const void *data, unsigned n)
{
    char buf[20];
    unsigned head = (unsigned)(fmt_u(fmt_s(buf, "frame "), n) - buf) + 2u;
    if (usb_tx_free() < head + n)
        return;
    outln(buf);
    usb_write(data, n);
}

static void send_screen(void)
{
    char buf[20];
    fmt_u(fmt_s(buf, "screen "), screen_now);
    outln(buf);
}

void shell_screen(unsigned screen)
{
    screen_now = (uint8_t)screen;
    if (streaming)
        send_screen();
}

static const char *cmd_ver(int argc, char **argv)
{
    (void)argc; (void)argv;
    outln("fosscope " FW_VERSION);
    return 0;
}

static void execute(char *s)
{
    char *argv[MAX_ARGS + 1];
    int argc = 0;
    while (*s && argc <= MAX_ARGS) {
        while (*s == ' ' || *s == '\t') *s++ = 0;
        if (!*s) break;
        argv[argc++] = s;
        while (*s && *s != ' ' && *s != '\t') s++;
    }
    if (argc == 0)
        return;

    /* adc marks commands that may use the ADC. A capture for the screen
       ends before them, and the screen starts another. */
    static const struct {
        const char *name;
        const char *(*fn)(int, char **);
        uint8_t adc;
    } cmds[] = {
        { "adc", cmd_adc, 1 }, { "afe", cmd_afe, 1 }, { "boot", cmd_boot, 1 }, { "cal", cmd_cal, 1 },
        { "cap", cmd_cap, 1 }, { "dump", cmd_dump, 1 }, { "gen", cmd_gen, 1 }, { "key", cmd_key, 0 },
        { "peek", cmd_peek, 0 }, { "poke", cmd_poke, 1 }, { "help", cmd_help, 0 },
        { "set", cmd_set, 0 }, { "shot", cmd_shot, 0 }, { "spew", cmd_spew, 0 }, { "stat", cmd_stat, 1 },
        { "stream", cmd_stream, 0 }, { "ver", cmd_ver, 0 }, { "zerocal", cmd_zerocal, 1 },
    };

    const char *err = "unknown command, try help";
    for (unsigned i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
        if (streq(cmds[i].name, argv[0])) {
            if (cmds[i].adc)
                acq_stop();
            err = cmds[i].fn(argc, argv);
            break;
        }
    }

    if (err) {
        out("err ");
        outln(err);
    } else {
        outln("ok");
    }
}

void shell_poll(void)
{
    static uint32_t seen;
    char buf[32];
    unsigned n;
    /* A new port session starts with no stream and no part command, even
       if the port closed and reopened while the main loop was busy. */
    if (usb_session() != seen) {
        seen = usb_session();
        streaming = 0;
        line_len = 0;
        line_overflow = 0;
    }
    if (!usb_ready())
        streaming = 0;
    while ((n = usb_read(buf, sizeof buf)) != 0) {
        for (unsigned i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\r' || c == '\n') {
                if (line_overflow) {
                    outln("err line too long");
                } else if (line_len) {
                    line[line_len] = 0;
                    execute(line);
                }
                line_len = 0;
                line_overflow = 0;
            } else if (line_len < LINE_MAX - 1) {
                line[line_len++] = c;
            } else {
                line_overflow = 1;
            }
        }
    }
}
