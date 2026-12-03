#include "board.h"

#define HSE_HZ       8000000u
#define HSI_HZ       8000000u
#define WAIT_LIMIT   200000u

volatile uint32_t g_ms;
uint32_t g_sysclk_hz = HSI_HZ;
int g_clock_from_hse;

void systick_handler(void) { g_ms++; }

void power_hold(void)
{
    RCC->APB2ENR |= RCC_APB2_IOPC;
    gpio_set(GPIOC, PIN_PWR_HOLD);
    gpio_mode(GPIOC, PIN_PWR_HOLD, GPIO_OUT_PP_50);
}

/* The battery switch stays on while POWER is physically held, so the unit
   switches off on button release. */
void power_release(void)
{
    gpio_clr(GPIOC, PIN_PWR_HOLD);
}

static int wait_set(REG *r, uint32_t mask, uint32_t want)
{
    for (uint32_t i = 0; i < WAIT_LIMIT; i++)
        if ((*r & mask) == want)
            return 1;
    return 0;
}

/* The stock bootloader jumps here without a reset and may leave the PLL
   running, so fall back to HSI before touching the PLL configuration. */
void clock_init(void)
{
    RCC->CR |= RCC_CR_HSION;
    wait_set(&RCC->CR, RCC_CR_HSIRDY, RCC_CR_HSIRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW_MASK) | RCC_CFGR_SW_HSI;
    wait_set(&RCC->CFGR, RCC_CFGR_SWS_MASK, RCC_CFGR_SWS_HSI);
    RCC->CR &= ~(RCC_CR_PLLON | RCC_CR_CSSON);
    wait_set(&RCC->CR, RCC_CR_PLLRDY, 0);
    RCC->CFGR = 0;
    RCC->CIR = 0x009F0000u;
    g_sysclk_hz = HSI_HZ;
    g_clock_from_hse = 0;

    RCC->CR = (RCC->CR & ~RCC_CR_HSEBYP) | RCC_CR_HSEON;
    if (!wait_set(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY)) {
        RCC->CR &= ~RCC_CR_HSEON;                       /* stay on HSI, ADC at 8 / 2 = 4 MHz */
        return;
    }

    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2;
    RCC->CFGR = RCC_CFGR_PLLSRC_HSE | RCC_CFGR_PLLMUL(9)
              | RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_ADCPRE_DIV6;
    RCC->CR |= RCC_CR_PLLON;
    if (!wait_set(&RCC->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY))
        return;
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW_MASK) | RCC_CFGR_SW_PLL;
    if (!wait_set(&RCC->CFGR, RCC_CFGR_SWS_MASK, RCC_CFGR_SWS_PLL))
        return;
    g_sysclk_hz = HSE_HZ * 9u;
    g_clock_from_hse = 1;
}

/* Undo whatever the bootloader left enabled. This skips GPIOC because it
   carries the power hold line. */
void peripherals_reset(void)
{
    for (unsigned i = 0; i < 3; i++) {
        NVIC_ICER(i) = 0xFFFFFFFFu;
        NVIC_ICPR(i) = 0xFFFFFFFFu;
    }
    RCC->APB1RSTR = 0xFFFFFFFFu;
    RCC->APB1RSTR = 0;
    RCC->APB1ENR = 0;
    const uint32_t apb2 = RCC_APB2_AFIO | RCC_APB2_IOPA | RCC_APB2_IOPB
                        | RCC_APB2_ADC1 | RCC_APB2_ADC2 | RCC_APB2_TIM1
                        | RCC_APB2_SPI1 | RCC_APB2_USART1;
    RCC->APB2RSTR = apb2;
    RCC->APB2RSTR = 0;
    for (unsigned i = 0; i < 7; i++)
        DMA1->CH[i].CCR = 0;
}

void systick_init(void)
{
    SYSTICK->LOAD = g_sysclk_hz / 1000u - 1u;
    SYSTICK->VAL = 0;
    SYSTICK->CTRL = 7u;                     /* HCLK source, interrupt, enable */
}

uint32_t micros(void)
{
    uint32_t ms, val;
    do {
        ms = g_ms;
        val = SYSTICK->VAL;
    } while (ms != g_ms);
    return ms * 1000u + (SYSTICK->LOAD - val) / (g_sysclk_hz / 1000000u);
}

/* Polls COUNTFLAG so delays work even if the SysTick interrupt never runs. */
void delay_ms(uint32_t ms)
{
    while (ms--)
        while (!(SYSTICK->CTRL & (1u << 16))) { }
}

void gpio_init(void)
{
    RCC->APB2ENR |= RCC_APB2_AFIO | RCC_APB2_IOPA | RCC_APB2_IOPB | RCC_APB2_IOPC;
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_MASK) | AFIO_MAPR_SWJ_SWDONLY;

    /* Analog front end parked on the least sensitive range, DC coupled. */
    afe_select(1, 5, 1);
    for (unsigned p = PIN_RELAY; p <= PIN_MUX_A + 2; p++)
        gpio_mode(GPIOA, p, GPIO_OUT_PP_50);
    gpio_clr(GPIOA, PIN_GEN);
    gpio_mode(GPIOA, PIN_GEN, GPIO_OUT_PP_50);
    gpio_mode(GPIOA, PIN_ADC_IN, GPIO_ANALOG);
    gpio_mode(GPIOA, PIN_VBAT, GPIO_ANALOG);

    static const struct { struct gpio *port; unsigned pin; } btn[] = {
        { GPIOA, PIN_BTN_DOWN }, { GPIOA, PIN_BTN_RUN },
        { GPIOC, PIN_BTN_LEFT }, { GPIOC, PIN_BTN_OK }, { GPIOC, PIN_BTN_RIGHT },
        { GPIOC, PIN_BTN_UP }, { GPIOC, PIN_BTN_MODE }, { GPIOC, PIN_BTN_AUTO },
        { GPIOC, PIN_BTN_POWER },
    };
    for (unsigned i = 0; i < sizeof btn / sizeof btn[0]; i++) {
        gpio_set(btn[i].port, btn[i].pin);
        gpio_mode(btn[i].port, btn[i].pin, GPIO_IN_PULL);
    }
}

/* Each virtual button holds until its own deadline, so several can be down
   at once. */
static uint32_t virt_on, virt_until[BTN_COUNT];

void buttons_virtual(uint32_t mask, uint32_t ms)
{
    for (unsigned b = 0; b < BTN_COUNT; b++)
        if (mask & 1u << b) {
            virt_until[b] = g_ms + ms;
            virt_on |= 1u << b;
        }
}

uint32_t buttons_raw(void)
{
    uint32_t a = GPIOA->IDR, c = GPIOC->IDR;
    for (unsigned b = 0; b < BTN_COUNT; b++)
        if ((virt_on & 1u << b) && (int32_t)(g_ms - virt_until[b]) >= 0)
            virt_on &= ~(1u << b);
    uint32_t m = virt_on;
#define DOWN(reg, pin, b) if (!((reg >> pin) & 1u)) m |= 1u << b
    DOWN(c, PIN_BTN_UP, BTN_UP);
    DOWN(a, PIN_BTN_DOWN, BTN_DOWN);
    DOWN(c, PIN_BTN_LEFT, BTN_LEFT);
    DOWN(c, PIN_BTN_RIGHT, BTN_RIGHT);
    DOWN(c, PIN_BTN_OK, BTN_OK);
    DOWN(c, PIN_BTN_MODE, BTN_MODE);
    DOWN(c, PIN_BTN_AUTO, BTN_AUTO);
    DOWN(a, PIN_BTN_RUN, BTN_RUN);
    DOWN(c, PIN_BTN_POWER, BTN_POWER);
#undef DOWN
    return m;
}

void afe_select(unsigned relay, unsigned mux, unsigned dc)
{
    uint32_t set = (relay ? 1u << PIN_RELAY : 0u) | (dc ? 1u << PIN_ACDC : 0u)
                 | (mux & 7u) << PIN_MUX_A;
    uint32_t all = 0x1Fu << PIN_RELAY;
    GPIOA->BSRR = set | (all & ~set) << 16;
}

void adc_init(void)
{
    RCC->APB2ENR |= RCC_APB2_ADC1;
    ADC1->CR1 = 0;
    ADC1->SMPR1 = 7u << 21;                         /* channel 17 (VREFINT) 239.5 cycles */
    ADC1->SMPR2 = 7u << (3 * ADC_CH_INPUT) | 7u << (3 * ADC_CH_VBAT);
    ADC1->SQR1 = 0;
    ADC1->CR2 = ADC_CR2_ADON | ADC_CR2_EXTTRIG | ADC_CR2_EXTSEL_SWSTART;
    delay_ms(2);
    ADC1->CR2 |= ADC_CR2_RSTCAL;
    wait_set(&ADC1->CR2, ADC_CR2_RSTCAL, 0);
    ADC1->CR2 |= ADC_CR2_CAL;
    wait_set(&ADC1->CR2, ADC_CR2_CAL, 0);
}

/* On the CH32F103, TSVREFE left on makes every channel read VREFINT, so it is
   enabled only for the internal channels 16 and 17. */
uint16_t adc_read(unsigned channel)
{
    if (channel >= 16) {
        if (!(ADC1->CR2 & ADC_CR2_TSVREFE)) {
            ADC1->CR2 |= ADC_CR2_TSVREFE;
            delay_ms(1);
        }
    } else if (ADC1->CR2 & ADC_CR2_TSVREFE) {
        ADC1->CR2 &= ~ADC_CR2_TSVREFE;
    }
    ADC1->SQR3 = channel;
    ADC1->CR2 |= ADC_CR2_SWSTART;
    wait_set(&ADC1->SR, ADC_SR_EOC, ADC_SR_EOC);
    return (uint16_t)ADC1->DR;
}

uint32_t adc_vdda_mv(void)
{
    uint32_t vref = adc_read_avg(ADC_CH_VREFINT, 16);
    return vref ? VREFINT_MV * 4095u / vref : 0;
}

uint16_t adc_read_avg(unsigned channel, unsigned n)
{
    uint32_t sum = 0;
    for (unsigned i = 0; i < n; i++)
        sum += adc_read(channel);
    return (uint16_t)((sum + n / 2) / n);
}
