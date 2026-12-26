#include <setjmp.h>
#include <string.h>

#include "pins.h"
#include "sdk.h"
#include "test.h"

/* The real main program and drivers on the stand-in SDK (tests/sdk): core 0
 * with a main board at the other end of the UART, then core 1 with a screen. */

#define main panel_main
int panel_main(void);
#include "main.c"
#undef main

static jmp_buf stop;

/* Runs until the test, in one of its hooks, jumps out. */
static void run_until_stop(void (*program)(void))
{
    if (setjmp(stop) == 0) {
        program();
    }
}

static void core0(void)
{
    panel_main();
}

static pad_cal some_cal(void)
{
    return (pad_cal){.rest = 32, .noise = 100, .full = 16 * 3000};
}

/* ---- the main board ----------------------------------------------------- */

static ps_link_rx rx;
static ps_link_greet greet;
static uint8_t seq;
static uint32_t down;
static uint8_t knob[4], source;
static int hits[PADS_COUNT], releases, released[PADS_COUNT];
static int answers[PADS_COUNT][8]; /* CALIBRATE_STATUS, by state */
static int passes;

static void to_panel(uint8_t type, const uint8_t *payload, size_t len)
{
    uint8_t f[PS_LINK_FRAME_MAX + 1] = {0};
    size_t n = ps_link_encode(f + 1, PS_LINK_FRAME_MAX, type, seq++, payload,
                              len);
    sdk_uart_in(f, n + 1);
}

static void say_hello(uint8_t kind)
{
    const ps_msg_hello h = {PS_LINK_VERSION, PS_LINK_MAIN, 1, 0, kind};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    to_panel(PS_LINK_HELLO, p, ps_link_pack_hello(p, &h));
}

static void calibrate(uint8_t pad, uint8_t action)
{
    const ps_msg_calibrate c = {pad, action};
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    to_panel(PS_LINK_CALIBRATE, p, ps_link_pack_calibrate(p, &c));
}

static void from_panel(uint8_t byte)
{
    ps_link_msg m;
    ps_msg_hello h;
    ps_msg_pad_hit hit;
    ps_msg_button b;
    ps_msg_knob k;
    ps_msg_power w;
    if (!ps_link_feed(&rx, byte, &m)) {
        return;
    }
    if (ps_link_unpack_hello(&m, &h) == PS_LINK_OK) {
        if (ps_link_greet_receive(&greet, &h) != PS_LINK_GREET_NOTHING) {
            say_hello(PS_LINK_HELLO_ANSWER);
        }
    } else if (ps_link_unpack_pad_hit(&m, &hit) == PS_LINK_OK) {
        hits[hit.pad]++;
    } else if (ps_link_unpack_button(&m, &b) == PS_LINK_OK) {
        down = (down & ~(1u << b.button)) | (uint32_t)b.down << b.button;
    } else if (ps_link_unpack_knob(&m, &k) == PS_LINK_OK) {
        knob[k.knob] = k.value;
    } else if (ps_link_unpack_power(&m, &w) == PS_LINK_OK) {
        source = w.level;
    } else if (m.type == PS_LINK_PAD_RELEASE) {
        releases++;
        released[m.payload[0]]++;
    } else if (m.type == PS_LINK_CALIBRATE_STATUS) {
        answers[m.payload[0]][m.payload[1] & 7]++;
    }
}

static int answered(int state)
{
    int n = 0;
    for (int i = 0; i < PADS_COUNT; i++) {
        n += answers[i][state];
    }
    return n;
}

/* ---- core 0 ------------------------------------------------------------- */

static void (*script)(int ms);

/* The status LED is written once in every pass. */
static void each_pass(uint pin, bool level)
{
    (void)level;
    if (pin != PIN_STATUS_LED || sdk_core1 == NULL) {
        return;
    }
    beat = beat + 1; /* core 1 lives, and takes its items */
    take_items();
    passes++;
    if (passes % 400 == 1) {
        say_hello((uint8_t)ps_link_greet_next(&greet));
    }
    if (passes % 2 == 0) {
        script(passes / 2);
    }
}

static void power_on(void (*with)(int ms))
{
    pad_cal cal[PADS_COUNT];
    sdk_reset();
    sim_flash_init(&sdk_flash, FLASH_STORE_AT, FLASH_BYTES);
    flash_dev f = sim_flash_dev(&sdk_flash);
    for (int i = 0; i < PADS_COUNT; i++) {
        cal[i] = some_cal();
    }
    CHECK(store_save(&f, cal));
    memset(&rx, 0, sizeof rx);
    memset(&greet, 0, sizeof greet);
    memset(hits, 0, sizeof hits);
    memset(released, 0, sizeof released);
    memset(answers, 0, sizeof answers);
    memset(knob, 0, sizeof knob);
    down = 0;
    releases = 0;
    source = 99;
    passes = 0;
    worst_us = 0;
    script = with;
    sdk_adc[6] = 1986; /* CC1 at 1.6 V */
    sdk_on_put = each_pass;
    sdk_on_uart = from_panel;
}

static void stop_at(int ms, int end)
{
    if (ms >= end) {
        longjmp(stop, 1);
    }
}

/* Every reading arrives where it belongs, at the pins of the RP2350's table of
 * functions (datasheet, 9.4). */
static void readings(int ms)
{
    if (ms == 400) {
        CHECK_EQ_I64(source, PS_LINK_POWER_3A);
        sdk_adc[2] = 4095;
        sdk_adc[5] = 2048;
    }
    if (ms >= 500 && ms < 500 + 60 * PADS_COUNT) {
        int n = (ms - 500) / 60, t = (ms - 500) % 60;
        sdk_pad[n] = t < 30 ? 2600 : 0;
        if (t == 59) { /* this one, and none of the later ones */
            for (int i = 0; i < PADS_COUNT; i++) {
                CHECK_EQ_I64(hits[i], i <= n);
            }
        }
    }
    if (ms >= 1600 && ms < 1600 + 32 * 20) {
        int n = (ms - 1600) / 20;
        sdk_buttons = 1u << n;
        if ((ms - 1600) % 20 == 19) {
            CHECK_EQ_I64(down, 1u << n);
        }
    }
    stop_at(ms, 2300);
}

static void test_readings(void)
{
    power_on(readings);
    run_until_stop(core0);
    CHECK_EQ_I64(sdk_baud[0], 2000000);
    CHECK_EQ_I64(sdk_function[PIN_UART_TX], GPIO_FUNC_UART);
    CHECK_EQ_I64(sdk_function[PIN_UART_RX], GPIO_FUNC_UART);
    CHECK(PIN_UART_TX % 4 == 0 && PIN_UART_RX % 4 == 1); /* UART0's TX, RX */
    for (int i = 0; i < PADS_COUNT; i++) {
        CHECK_EQ_I64(hits[i], 1);
    }
    CHECK(releases >= PADS_COUNT);
    CHECK_EQ_I64(knob[0], 127);
    CHECK_EQ_I64(knob[1], 0);
    CHECK(knob[3] == 63 || knob[3] == 64);
    CHECK_EQ_I64(strlen(sdk_order), 0);
    CHECK(worst_us > 240 && worst_us < 300); /* the scan alone: 253 */
}

/* A reset is answered for every pad and then stored: one erase, one program,
 * no pad sounding meanwhile. */
static void reset_all(int ms)
{
    if (ms == 400) {
        sdk_pad[5] = 2600;
    }
    if (ms == 500) {
        CHECK_EQ_I64(hits[5], 1);
        calibrate(PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_RESET);
    }
    if (ms == 1500) {
        sdk_pad[5] = 0;
    }
    stop_at(ms, 1700);
}

static void test_reset_is_answered(void)
{
    pad_cal back[PADS_COUNT], defaults[PADS_COUNT];
    power_on(reset_all);
    flash_dev f = sim_flash_dev(&sdk_flash);
    run_until_stop(core0);
    CHECK_EQ_I64(answered(PS_LINK_CALIBRATE_DONE), PADS_COUNT);
    CHECK_EQ_I64(answered(PS_LINK_CALIBRATE_FAILED), 0);
    CHECK(strcmp(sdk_order, "EP") == 0);
    CHECK_EQ_I64(hits[5], 1);
    CHECK(releases >= 1);
    CHECK(store_load(&f, back));
    pads_cal_defaults(defaults);
    CHECK(memcmp(back, defaults, sizeof back) == 0);
}

/* The flash fails: the main board is told for which pad. */
static void failing_flash(int ms)
{
    if (ms == 400) {
        sdk_flash.fail_at = sdk_flash.writes + 2; /* the program */
        calibrate(3, PS_LINK_CALIBRATE_RESET);
    }
    if (ms == 1400) {
        CHECK_EQ_I64(answers[3][PS_LINK_CALIBRATE_DONE], 1);
        CHECK_EQ_I64(answers[3][PS_LINK_CALIBRATE_NOT_STORED], 1);
        CHECK_EQ_I64(answered(PS_LINK_CALIBRATE_NOT_STORED), 1);
        calibrate(8, PS_LINK_CALIBRATE_RESET); /* now it works: both */
    }
    stop_at(ms, 2400);
}

static void test_flash_fault_is_told(void)
{
    pad_cal back[PADS_COUNT], defaults[PADS_COUNT];
    power_on(failing_flash);
    flash_dev f = sim_flash_dev(&sdk_flash);
    run_until_stop(core0);
    CHECK_EQ_I64(answers[8][PS_LINK_CALIBRATE_DONE], 1);
    CHECK_EQ_I64(answered(PS_LINK_CALIBRATE_NOT_STORED), 1);
    CHECK(store_load(&f, back));
    pads_cal_defaults(defaults);
    CHECK(back[3].full == defaults[3].full && back[8].full == defaults[8].full);
    CHECK(back[0].full == some_cal().full);
}

/* A new image in slot 1 is confirmed once, although somebody calibrates; the
 * calibration goes on and is answered. */
static bool confirmed_now(void)
{
    flash_dev f = sim_flash_dev(&sdk_flash);
    slot_info s;
    slot_read(&f, 1, &s);
    return s.confirmed;
}

static int confirmed_ms;

static void new_image(int ms)
{
    if (ms == 3000) {
        calibrate(2, PS_LINK_CALIBRATE_START);
    }
    if (confirmed_ms == 0 && confirmed_now()) {
        confirmed_ms = ms;
        CHECK_EQ_I64(answers[2][PS_LINK_CALIBRATE_RUNNING], 1);
        CHECK_EQ_I64(answered(PS_LINK_CALIBRATE_FAILED), 0);
    }
    /* the sheet pressed three times, late */
    if (ms >= 20000 && ms < 23000) {
        sdk_pad[2] = ms % 1000 < 400 ? 3000 : 0;
    }
    stop_at(ms, 27000);
}

static void test_confirm(void)
{
    uint8_t page[FLASH_PAGE];
    power_on(new_image);
    slot_header(page, 1000, 0, 5);
    memcpy(sdk_flash.cell + FLASH_SLOT_AT(1), page, sizeof page);
    sdk_dog.scratch[SCRATCH_SLOT] = SLOT_NOTE | 1;
    confirmed_ms = 0;
    run_until_stop(core0);
    CHECK(confirmed_ms > 14000 && confirmed_ms < 16000);
    CHECK_EQ_I64(answers[2][PS_LINK_CALIBRATE_DONE], 1);
    CHECK(strcmp(sdk_order, "PEP") == 0); /* confirmed, calibration saved */
}

/* Nobody calibrates: it does not wait longer than needed. */
static void quiet(int ms)
{
    if (confirmed_ms == 0 && confirmed_now()) {
        confirmed_ms = ms;
    }
    stop_at(ms, 7000);
}

static void test_confirm_soon(void)
{
    uint8_t page[FLASH_PAGE];
    power_on(quiet);
    slot_header(page, 1000, 0, 5);
    memcpy(sdk_flash.cell + FLASH_SLOT_AT(1), page, sizeof page);
    sdk_dog.scratch[SCRATCH_SLOT] = SLOT_NOTE | 1;
    confirmed_ms = 0;
    run_until_stop(core0);
    CHECK(confirmed_ms >= 5000 && confirmed_ms < 5200);
    CHECK(strcmp(sdk_order, "P") == 0);
}

static void to_bootloader(int ms)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    if (ms == 400) {
        to_panel(PS_LINK_ENTER_BOOTLOADER, p,
                 ps_link_pack_enter_bootloader(p));
    }
    stop_at(ms, 500);
}

/* Ordered in the same moment as a reset: answered, stored, then left. */
static void reset_then_bootloader(int ms)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    if (ms == 400) {
        calibrate(PS_LINK_PAD_ALL, PS_LINK_CALIBRATE_RESET);
        to_panel(PS_LINK_ENTER_BOOTLOADER, p,
                 ps_link_pack_enter_bootloader(p));
    }
    stop_at(ms, 1500);
}

static void jump_out(void)
{
    CHECK(uart_sent()); /* nothing is cut off by the restart */
    longjmp(stop, 1);
}

/* Pads held when the panel leaves; with a reset there is a flash write, which
 * releases them too, in between. */
static bool with_reset;

static void held_then_bootloader(int ms)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    if (ms == 400) {
        sdk_pad[5] = sdk_pad[16] = 2600;
    }
    if (ms == 500) {
        CHECK(hits[5] == 1 && hits[16] == 1);
        CHECK_EQ_I64(releases, 0);
        if (with_reset) {
            calibrate(0, PS_LINK_CALIBRATE_RESET);
        }
        to_panel(PS_LINK_ENTER_BOOTLOADER, p,
                 ps_link_pack_enter_bootloader(p));
    }
    stop_at(ms, 1500);
}

static void test_bootloader_releases_pads(void)
{
    for (int i = 0; i < 2; i++) {
        with_reset = i;
        power_on(held_then_bootloader);
        sdk_on_reboot = jump_out;
        run_until_stop(core0);
        CHECK(sdk_rebooted);
        for (int pad = 0; pad < PADS_COUNT; pad++) {
            CHECK_EQ_I64(released[pad], pad == 5 || pad == 16);
        }
    }
}

static void test_bootloader(void)
{
    power_on(to_bootloader);
    sdk_on_reboot = jump_out;
    run_until_stop(core0);
    CHECK(sdk_rebooted);
    CHECK_EQ_I64(sdk_dog.scratch[SCRATCH_ORDER], ORDER_UPDATE);
    CHECK_EQ_I64(strlen(sdk_order), 0);

    power_on(reset_then_bootloader);
    sdk_on_reboot = jump_out;
    run_until_stop(core0);
    CHECK(sdk_rebooted);
    CHECK_EQ_I64(answered(PS_LINK_CALIBRATE_DONE), PADS_COUNT);
    CHECK(strcmp(sdk_order, "EP") == 0);
}

/* ---- core 1 ------------------------------------------------------------- */

static uint16_t glass[GFX_W * GFX_H]; /* the screen's memory */
static uint8_t code, args[16], madctl;
static unsigned have, across, along;
static unsigned range[4]; /* x from, to, y from, to */
static uint64_t released_ns, awake_ns, end_ns;
static bool lit;

static void screen_takes(uint bits, uint16_t value)
{
    CHECK(!sdk_level[PIN_LCD_CS]);
    if (!sdk_level[PIN_LCD_DC]) {
        CHECK_EQ_I64(bits, 8);
        code = (uint8_t)value;
        have = 0;
        CHECK(sdk_level[PIN_LCD_RESET] && sdk_ns - released_ns >= 120000000);
        awake_ns = code == 0x11 ? sdk_ns : awake_ns;
        if (code == 0x29) {
            CHECK(sdk_ns - awake_ns >= 120000000);
            lit = true;
        }
        across = range[0];
        along = range[2];
    } else if (code == 0x2C) {
        CHECK_EQ_I64(bits, 16);
        if (across < GFX_W && along < GFX_H) {
            glass[along * GFX_W + across] = value;
        }
        if (++across > range[1]) {
            across = range[0];
            along++;
        }
    } else if (have < sizeof args) {
        args[have++] = (uint8_t)value;
        if ((code == 0x2A || code == 0x2B) && have == 4) {
            range[code == 0x2B ? 2 : 0] = args[0] * 256u + args[1];
            range[code == 0x2B ? 3 : 1] = args[2] * 256u + args[3];
        }
        madctl = code == 0x36 ? args[0] : madctl;
    }
}

static void reset_pin(uint pin, bool level)
{
    if (pin == PIN_LCD_RESET && level) {
        released_ns = sdk_ns;
    }
}

static void until_end(void)
{
    if (sdk_backlight > 0) {
        CHECK(lit); /* never before there is a picture */
    }
    if (sdk_ns > end_ns) {
        longjmp(stop, 1);
    }
}

static void put_message(uint8_t type, const uint8_t *p, size_t n)
{
    ui_item i = {.kind = UI_MESSAGE};
    i.msg.type = type;
    i.msg.len = (uint8_t)n;
    memcpy(i.msg.payload, p, n);
    CHECK(spsc_put(&queue, &i));
}

/* What a high and a low bit look like on the wire, from the program itself. */
static void check_led_program(void)
{
    for (int bit = 0; bit < 2; bit++) {
        int at = 0, high = 0, low = 0, x = 0;
        do {
            uint16_t c = sdk_pio_code[at];
            *(c >> 12 & 1 ? &high : &low) += 1 + (c >> 8 & 15);
            if (c >> 13 == 3) { /* OUT X, 1 */
                CHECK_EQ_I64(c & 0xFF, 0x21);
                x = bit;
                at++;
            } else if (c >> 13 == 0) { /* JMP: always, or if X is 0 */
                at = (c >> 5 & 7) == 0 || x == 0 ? c & 31 : at + 1;
            } else {
                CHECK_EQ_I64(c & 0xE0FF, 0xA042);
                at = at == (int)sdk_sm.wrap ? 0 : at + 1;
            }
        } while (at != 0);
        CHECK_EQ_I64(high + low, 20); /* at 16 MHz: 1.25 us */
        CHECK_EQ_I64(high, bit ? 11 : 5);
    }
    CHECK(sdk_sm.div > 9.374f && sdk_sm.div < 9.376f);
    CHECK(!sdk_sm.right && sdk_sm.pull_bits == 24);
    CHECK_EQ_I64(sdk_sm.side_pin, PIN_LED_DATA);
}

static void test_core1(void)
{
    uint8_t p[PS_LINK_PAYLOAD_MAX];
    const ps_msg_page page = {PS_LINK_PAGE_MIXER};
    ps_msg_leds l = {.first = 48, .count = 1};
    l.led[0].colour = ps_link_rgb565(255, 0, 0);
    sdk_reset();
    pins_init();
    CHECK(!sdk_level[PIN_LED_DATA] && !sdk_level[PIN_BACKLIGHT] &&
          !sdk_level[PIN_LCD_RESET] && sdk_level[PIN_LCD_CS]);
    spsc_init(&queue, queue_store, UI_QUEUE, sizeof queue_store[0]);
    ui_item power = {.kind = UI_POWER, .value = PS_LINK_POWER_3A};
    CHECK(spsc_put(&queue, &power));
    put_message(PS_LINK_PAGE, p, ps_link_pack_page(p, &page));
    put_message(PS_LINK_LEDS_BLOCK, p, ps_link_pack_leds(p, &l));
    sdk_on_spi = screen_takes;
    sdk_on_put = reset_pin;
    sdk_on_idle = until_end;
    end_ns = sdk_ns + 700000000;
    run_until_stop(core1_main);
    sdk_on_idle = NULL;

    CHECK_EQ_I64(sdk_spi_hz[0], 10000000);
    CHECK_EQ_I64(sdk_function[PIN_LCD_SCK], GPIO_FUNC_SPI);
    CHECK_EQ_I64(sdk_function[PIN_LCD_MOSI], GPIO_FUNC_SPI);
    CHECK(PIN_LCD_SCK % 4 == 2 && PIN_LCD_MOSI % 4 == 3); /* SPI0's SCK, TX */
    CHECK_EQ_I64(sdk_function[PIN_BACKLIGHT], GPIO_FUNC_PWM);
    CHECK_EQ_I64(sdk_function[PIN_LED_DATA], GPIO_FUNC_PIO0);
    CHECK_EQ_I64(madctl, 0x68);
    CHECK(memcmp(glass, frame_buffer, sizeof glass) == 0);
    CHECK_EQ_I64(interface.screen.page, PS_LINK_PAGE_MIXER);
    CHECK_EQ_I64(sdk_backlight, 1000);
    CHECK_EQ_I64(sdk_led_words, LEDS_COUNT);
    CHECK(sdk_led_frames > 35 && sdk_led_frames < 45); /* one in 16 ms */
    CHECK(sdk_led[48] >> 16 == 0xFF && sdk_led[0] == 0); /* red, no green */
    check_led_program();

    /* a small rectangle in the middle, by itself */
    memset(glass, 0, sizeof glass);
    lcd_send(frame_buffer, (gfx_rect){37, 101, 5, 3});
    CHECK(!lcd_ready() && !sdk_level[PIN_LCD_CS]);
    while (!lcd_ready()) {
        busy_wait_us_32(1);
    }
    CHECK(sdk_level[PIN_LCD_CS]);
    int wrong = 0;
    for (int i = 0; i < GFX_W * GFX_H; i++) {
        int x = i % GFX_W, y = i / GFX_W;
        bool in = x >= 37 && x < 42 && y >= 101 && y < 104;
        wrong += glass[i] != (in ? frame_buffer[i] : 0);
    }
    CHECK_EQ_I64(wrong, 0);
}

/* The bootloader's area is out of reach. */
static void test_flash_limits(void)
{
    uint8_t page[FLASH_PAGE] = {0};
    sdk_reset();
    flash_dev f = flash_panel();
    CHECK(!f.erase(f.ctx, 0) && !f.erase(f.ctx, FLASH_BOOT_BYTES - 4096));
    CHECK(!f.program(f.ctx, FLASH_BOOT_BYTES - 256, page));
    CHECK(!f.program(f.ctx, FLASH_BOOT_BYTES + 1, page));
    CHECK(!f.erase(f.ctx, FLASH_BYTES));
    CHECK_EQ_I64(strlen(sdk_order), 0);
}

int main(void)
{
    test_readings();
    test_reset_is_answered();
    test_flash_fault_is_told();
    test_confirm();
    test_confirm_soon();
    test_bootloader();
    test_bootloader_releases_pads();
    test_core1();
    test_flash_limits();
    CHECK_EQ_I64(sdk_faults, 0);
    return TEST_RESULT();
}
