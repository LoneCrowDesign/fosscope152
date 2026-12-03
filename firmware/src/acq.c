/* TIM1 compare 1 triggers each ADC conversion of the input, as in the OEM
   firmware, and DMA1 channel 1 moves every result into acq_buf. PA8, the
   TIM1_CH1 pin, stays a GPIO for the LCD reset, so the enabled timer
   output never reaches it. */
#include "acq.h"
#include "board.h"

/* ADC sample times, in half cycles, for SMPx codes 0..7 */
static const uint16_t smp_half[8] = { 3, 15, 27, 57, 83, 111, 143, 479 };
#define CONV_HALF 25u            /* 12.5 cycles of conversion after sampling */

uint16_t acq_buf[ACQ_MAX];

/* Timer clocks per sample split into PSC and ARR. Returns the ticks used. */
static uint32_t split_ticks(uint32_t ticks, uint32_t *psc, uint32_t *arr)
{
    *psc = (ticks - 1u) / 65536u;
    *arr = (ticks + *psc) / (*psc + 1u) - 1u;
    return (*psc + 1u) * (*arr + 1u);
}

static uint16_t saved_smpr2;
static uint8_t running, circular;
static uint16_t conv_us;         /* one conversion at the sample time in use */

static int start(uint32_t ticks, unsigned n, struct acq_info *info, int circ)
{
    uint32_t tim_hz = g_sysclk_hz;                        /* APB2 runs undivided */
    uint32_t adc_div = g_clock_from_hse ? 6u : 2u;        /* ADCPRE set by clock_init */
    if (n == 0 || n > ACQ_MAX || ticks == 0)
        return -1;
    acq_stop();

    /* The fastest conversion is 14 ADC cycles. */
    uint32_t min_ticks = 14u * adc_div;
    if (ticks < min_ticks)
        ticks = min_ticks;
    uint32_t psc, arr;
    ticks = split_ticks(ticks, &psc, &arr);

    /* Longest sample time that still fits one conversion per tick. */
    unsigned smp = 0;
    while (smp < 7 && (smp_half[smp + 1] + CONV_HALF) * adc_div <= ticks * 2u)
        smp++;

    RCC->AHBENR |= RCC_AHB_DMA1;
    RCC->APB2ENR |= RCC_APB2_TIM1;
    TIM1->CR1 = 0;

    struct dma_ch *ch = &DMA1->CH[0];
    ch->CCR = 0;
    DMA1->IFCR = 0xFu;                                    /* channel 1 flags */
    ch->CPAR = (uint32_t)&ADC1->DR;
    ch->CMAR = (uint32_t)acq_buf;
    ch->CNDTR = n;
    ch->CCR = DMA_CCR_MINC | DMA_CCR_PSIZE16 | DMA_CCR_MSIZE16 | DMA_CCR_EN
            | (circ ? DMA_CCR_CIRC : 0u);

    uint32_t smpr2 = ADC1->SMPR2;
    saved_smpr2 = (uint16_t)(smpr2 >> (3 * ADC_CH_INPUT) & 7u);
    ADC1->SMPR2 = (smpr2 & ~(7u << (3 * ADC_CH_INPUT))) | smp << (3 * ADC_CH_INPUT);
    ADC1->SQR3 = ADC_CH_INPUT;
    (void)ADC1->DR;
    ADC1->CR2 = ADC_CR2_ADON | ADC_CR2_DMA | ADC_CR2_EXTTRIG | ADC_CR2_EXTSEL_TIM1_CC1;

    TIM1->PSC = psc;
    TIM1->ARR = arr;
    TIM1->CCR1 = (arr + 1u) / 2u;
    TIM1->CCMR1 = TIM_CCMR1_OC1M_PWM1 | TIM_CCMR1_OC1PE;
    TIM1->CCER = TIM_CCER_CC1E;
    TIM1->BDTR = TIM_BDTR_MOE;
    TIM1->EGR = TIM_EGR_UG;
    TIM1->CNT = 0;        /* UG does not clear CNT on this part */
    TIM1->SR = 0;

    conv_us = (uint16_t)((smp_half[smp] + CONV_HALF) * adc_div / 2u / (tim_hz / 1000000u) + 1u);

    if (info) {
        info->ticks = ticks;
        info->timer_hz = tim_hz;
        info->sample_cycles2 = smp_half[smp];
        info->elapsed_us = 0;
    }
    running = 1;
    circular = (uint8_t)circ;
    TIM1->CR1 = TIM_CR1_CEN;
    return 0;
}

int acq_start(uint32_t rate_hz, unsigned n, struct acq_info *info)
{
    if (rate_hz == 0)
        return -1;
    return start((g_sysclk_hz + rate_hz / 2u) / rate_hz, n, info, 0);
}

int acq_start_ring(uint32_t rate_mhz, struct acq_info *info)
{
    if (rate_mhz == 0)
        return -1;
    uint64_t t = ((uint64_t)g_sysclk_hz * 1000u + rate_mhz / 2u) / rate_mhz;
    return start(t > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)t, ACQ_RING, info, 1);
}

unsigned acq_ring_head(void)
{
    return (ACQ_RING - DMA1->CH[0].CNDTR) & (ACQ_RING - 1u);
}

int acq_done(void)
{
    return running && !circular && (DMA1->ISR & DMA_ISR_TCIF1);
}

int acq_running(void)
{
    return running;
}

void acq_stop(void)
{
    if (!running)
        return;
    TIM1->CR1 = 0;
    /* The last trigger may have started a conversion. Changing the ADC
       under it makes it read full scale, and the next capture's DMA takes
       that as its first sample, so let it finish and drop it. */
    uint32_t t0 = micros();
    while (micros() - t0 < conv_us)
        ;
    (void)ADC1->DR;
    DMA1->CH[0].CCR = 0;
    DMA1->IFCR = 0xFu;
    ADC1->CR2 = ADC_CR2_ADON | ADC_CR2_EXTTRIG | ADC_CR2_EXTSEL_SWSTART;
    ADC1->SMPR2 = (ADC1->SMPR2 & ~(7u << (3 * ADC_CH_INPUT)))
                | (uint32_t)saved_smpr2 << (3 * ADC_CH_INPUT);
    running = 0;
}

int acq_capture(uint32_t rate_hz, unsigned n, struct acq_info *info)
{
    struct acq_info local;
    if (!info)
        info = &local;
    if (acq_start(rate_hz, n, info) != 0)
        return -1;
    uint64_t span_us = (uint64_t)n * info->ticks * 1000000u / info->timer_hz;
    uint32_t limit_ms = (uint32_t)(span_us / 1000u) + 50u;
    uint32_t t0 = micros(), start_ms = g_ms;
    int rc = 0;
    while (!acq_done()) {
        if (g_ms - start_ms > limit_ms) {
            rc = -1;
            break;
        }
    }
    info->elapsed_us = micros() - t0;
    acq_stop();
    return rc;
}

uint32_t gen_set(uint32_t hz, unsigned duty_pct)
{
    if (hz == 0) {
        TIM2->CR1 = 0;
        gpio_clr(GPIOA, PIN_GEN);
        gpio_mode(GPIOA, PIN_GEN, GPIO_OUT_PP_50);
        return 0;
    }
    if (duty_pct > 100u)
        duty_pct = 100u;

    /* PCLK1 is the system clock on HSI and half of it on HSE, where the
       APB1 timer clock doubles back up, so TIM2 counts at the system clock. */
    uint32_t tim_hz = g_sysclk_hz;
    uint32_t ticks = (tim_hz + hz / 2u) / hz;
    if (ticks < 2u)
        ticks = 2u;
    uint32_t psc, arr;
    ticks = split_ticks(ticks, &psc, &arr);

    RCC->APB1ENR |= RCC_APB1_TIM2;
    TIM2->CR1 = 0;
    TIM2->PSC = psc;
    TIM2->ARR = arr;
    TIM2->CCR1 = (arr + 1u) * duty_pct / 100u;
    TIM2->CCMR1 = TIM_CCMR1_OC1M_PWM1 | TIM_CCMR1_OC1PE;
    TIM2->CCER = TIM_CCER_CC1E;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->CNT = 0;
    TIM2->CR1 = TIM_CR1_CEN;
    gpio_mode(GPIOA, PIN_GEN, GPIO_AF_PP_50);
    return (uint32_t)((uint64_t)tim_hz * 1000u / ticks);
}
