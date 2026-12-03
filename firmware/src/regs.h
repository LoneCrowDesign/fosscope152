/* STM32F103 / CH32F103 register layout, only the blocks this firmware touches.
   Offsets follow ST RM0008. */
#ifndef REGS_H
#define REGS_H

#include <stdint.h>

#define REG volatile uint32_t

struct gpio  { REG CRL, CRH, IDR, ODR, BSRR, BRR, LCKR; };
struct rcc   { REG CR, CFGR, CIR, APB2RSTR, APB1RSTR, AHBENR, APB2ENR, APB1ENR, BDCR, CSR; };
struct afio  { REG EVCR, MAPR, EXTICR[4], RESERVED, MAPR2; };
struct adc   { REG SR, CR1, CR2, SMPR1, SMPR2, JOFR[4], HTR, LTR, SQR1, SQR2, SQR3, JSQR, JDR[4], DR; };
struct flash { REG ACR, KEYR, OPTKEYR, SR, CR, AR, RESERVED, OBR, WRPR; };
struct dma_ch { REG CCR, CNDTR, CPAR, CMAR, RESERVED; };
struct dma   { REG ISR, IFCR; struct dma_ch CH[7]; };
struct systick { REG CTRL, LOAD, VAL, CALIB; };
struct tim   { REG CR1, CR2, SMCR, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT, PSC, ARR, RCR,
               CCR1, CCR2, CCR3, CCR4, BDTR, DCR, DMAR; };

#define GPIOA   ((struct gpio *)0x40010800u)
#define GPIOB   ((struct gpio *)0x40010C00u)
#define GPIOC   ((struct gpio *)0x40011000u)
#define RCC     ((struct rcc *)0x40021000u)
#define AFIO    ((struct afio *)0x40010000u)
#define ADC1    ((struct adc *)0x40012400u)
#define FLASH   ((struct flash *)0x40022000u)
#define DMA1    ((struct dma *)0x40020000u)
#define SYSTICK ((struct systick *)0xE000E010u)
#define TIM1    ((struct tim *)0x40012C00u)
#define TIM2    ((struct tim *)0x40000000u)

#define NVIC_ISER(n) (*(REG *)(0xE000E100u + 4u * (n)))
#define NVIC_ICER(n) (*(REG *)(0xE000E180u + 4u * (n)))
#define NVIC_ICPR(n) (*(REG *)(0xE000E280u + 4u * (n)))
#define SCB_AIRCR    (*(REG *)0xE000ED0Cu)
#define SCB_VTOR     (*(REG *)0xE000ED08u)
#define SCB_CFSR     (*(REG *)0xE000ED28u)
#define SCB_HFSR     (*(REG *)0xE000ED2Cu)
#define SCB_BFAR     (*(REG *)0xE000ED38u)

/* RCC_CR */
#define RCC_CR_HSION    (1u << 0)
#define RCC_CR_HSIRDY   (1u << 1)
#define RCC_CR_HSEON    (1u << 16)
#define RCC_CR_HSERDY   (1u << 17)
#define RCC_CR_HSEBYP   (1u << 18)
#define RCC_CR_CSSON    (1u << 19)
#define RCC_CR_PLLON    (1u << 24)
#define RCC_CR_PLLRDY   (1u << 25)

/* RCC_CFGR */
#define RCC_CFGR_SW_MASK    (3u << 0)
#define RCC_CFGR_SW_HSI     (0u << 0)
#define RCC_CFGR_SW_PLL     (2u << 0)
#define RCC_CFGR_SWS_MASK   (3u << 2)
#define RCC_CFGR_SWS_HSI    (0u << 2)
#define RCC_CFGR_SWS_PLL    (2u << 2)
#define RCC_CFGR_PPRE1_DIV2 (4u << 8)
#define RCC_CFGR_ADCPRE_DIV6 (2u << 14)
#define RCC_CFGR_PLLSRC_HSE (1u << 16)
#define RCC_CFGR_PLLMUL(n)  (((uint32_t)(n) - 2u) << 18)

/* Enable bits */
#define RCC_AHB_DMA1    (1u << 0)
#define RCC_APB2_AFIO   (1u << 0)
#define RCC_APB2_IOPA   (1u << 2)
#define RCC_APB2_IOPB   (1u << 3)
#define RCC_APB2_IOPC   (1u << 4)
#define RCC_APB2_ADC1   (1u << 9)
#define RCC_APB2_ADC2   (1u << 10)
#define RCC_APB2_TIM1   (1u << 11)
#define RCC_APB2_SPI1   (1u << 12)
#define RCC_APB2_USART1 (1u << 14)
#define RCC_APB1_TIM2   (1u << 0)
#define RCC_APB1_USB    (1u << 23)

/* USB full-speed device. Packet memory is 16-bit words at a 32-bit stride,
   addressed here by byte offset within the 512-byte buffer space. */
#define USB_EPR(n)  (*(REG *)(0x40005C00u + 4u * (n)))
#define USB_CNTR    (*(REG *)0x40005C40u)
#define USB_ISTR    (*(REG *)0x40005C44u)
#define USB_DADDR   (*(REG *)0x40005C4Cu)
#define USB_BTABLE  (*(REG *)0x40005C50u)
#define USB_PMA(off) (*(volatile uint16_t *)(0x40006000u + 2u * (off)))
#define USB_IRQ_LP  20u

/* FLASH_ACR */
#define FLASH_ACR_LATENCY_2 (2u << 0)
#define FLASH_ACR_PRFTBE    (1u << 4)

/* FLASH_SR, FLASH_CR */
#define FLASH_SR_BSY      (1u << 0)
#define FLASH_SR_PGERR    (1u << 2)
#define FLASH_SR_WRPRTERR (1u << 4)
#define FLASH_SR_EOP      (1u << 5)
#define FLASH_CR_PG       (1u << 0)
#define FLASH_CR_PER      (1u << 1)
#define FLASH_CR_STRT     (1u << 6)
#define FLASH_CR_LOCK     (1u << 7)
#define FLASH_KEY1        0x45670123u
#define FLASH_KEY2        0xCDEF89ABu

/* AFIO_MAPR SWJ_CFG, JTAG off and SWD kept */
#define AFIO_MAPR_SWJ_MASK    (7u << 24)
#define AFIO_MAPR_SWJ_SWDONLY (2u << 24)

/* ADC */
#define ADC_SR_EOC      (1u << 1)
#define ADC_CR2_ADON    (1u << 0)
#define ADC_CR2_CAL     (1u << 2)
#define ADC_CR2_RSTCAL  (1u << 3)
#define ADC_CR2_EXTSEL_SWSTART (7u << 17)
#define ADC_CR2_EXTTRIG (1u << 20)
#define ADC_CR2_DMA     (1u << 8)
#define ADC_CR2_EXTSEL_TIM1_CC1 (0u << 17)

/* TIM */
#define TIM_CR1_CEN     (1u << 0)
#define TIM_EGR_UG      (1u << 0)
#define TIM_CCMR1_OC1M_PWM1 (6u << 4)
#define TIM_CCMR1_OC1PE (1u << 3)
#define TIM_CCER_CC1E   (1u << 0)
#define TIM_BDTR_MOE    (1u << 15)

/* DMA channel */
#define DMA_CCR_EN      (1u << 0)
#define DMA_CCR_CIRC    (1u << 5)
#define DMA_CCR_MINC    (1u << 7)
#define DMA_CCR_PSIZE16 (1u << 8)
#define DMA_CCR_MSIZE16 (1u << 10)
#define DMA_ISR_TCIF1   (1u << 1)
#define DMA_IFCR_CGIF1  (1u << 0)
#define ADC_CR2_SWSTART (1u << 22)
#define ADC_CR2_TSVREFE (1u << 23)

/* GPIO pin configuration nibble, CNF in bits 3..2 and MODE in bits 1..0 */
#define GPIO_ANALOG     0x0u
#define GPIO_IN_FLOAT   0x4u
#define GPIO_IN_PULL    0x8u    /* ODR bit picks up (1) or down (0) */
#define GPIO_OUT_PP_50  0x3u
#define GPIO_AF_PP_50   0xBu

static inline void gpio_mode(struct gpio *g, unsigned pin, uint32_t cfg)
{
    REG *r = pin < 8 ? &g->CRL : &g->CRH;
    unsigned sh = (pin & 7u) * 4u;
    *r = (*r & ~(0xFu << sh)) | (cfg << sh);
}

static inline void gpio_set(struct gpio *g, unsigned pin) { g->BSRR = 1u << pin; }
static inline void gpio_clr(struct gpio *g, unsigned pin) { g->BRR = 1u << pin; }
static inline int  gpio_get(struct gpio *g, unsigned pin) { return (g->IDR >> pin) & 1u; }

#endif
