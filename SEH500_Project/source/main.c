#include "board.h"
#include "peripherals.h"
#include "pin_mux.h"
#include "clock_config.h"
#include "MK66F18.h"
#include "fsl_debug_console.h"
#include <stdbool.h>

/* Shared data structure matching byte offsets in waste_logic.s */
typedef struct {
    uint32_t distance_cm;     /* Offset #0  */
    uint32_t fill_pct;        /* Offset #4  */
    uint32_t alert_level;     /* Offset #8:  0 = OK, 1 = HALF-FULL, 2 = FULL */
    uint32_t threshold_pct;   /* Offset #12: Full warning threshold (%) */
    uint32_t sample_count;    /* Offset #16: Total valid readings processed */
    uint32_t peak_fill_pct;   /* Offset #20: Peak fill percentage recorded */
} WasteResult_t;

//uint32_t is used because it uses the perfect allocation of bytes used by the microprocessor to store values.

extern uint32_t filter_echo_ticks(uint32_t new_tick,
                                  uint32_t *history_buf,
                                  uint32_t sample_count);

extern void process_waste_level(uint32_t filtered_ticks,
                                uint32_t empty_cm,
                                uint32_t full_buffer_cm,
                                WasteResult_t *out);


volatile uint32_t echo_start_ticks = 0;
volatile uint32_t echo_elapsed_ticks = 0;
volatile bool echo_ready = false;
volatile bool force_measure = false;

/* PORTD Interrupt Service Routine: handles HC-SR04 Echo edges and SW2 button */
void PORTD_IRQHandler(void) {
    uint32_t flags = PORTD->ISFR;

    /* PTD3: Echo rising/falling edge capture */
    if (flags & (1U << 3)) {
        PORTD->ISFR = (1U << 3);
        if (GPIOD->PDIR & (1U << 3)) {


        	/*------------------------AI-Generated-Code--------------------------*/

            echo_start_ticks = PIT->CHANNEL[0].CVAL;
        } else {
            uint32_t end_ticks = PIT->CHANNEL[0].CVAL;
            /* PIT counts down; unsigned subtraction handles 32-bit wrap around */
            echo_elapsed_ticks = echo_start_ticks - end_ticks;
            echo_ready = true;
        }
    }
    		/*----------------------------------------------------------------*/

    /* PTD11: Onboard SW2 button press triggers immediate reading */
    if (flags & (1U << 11)) {
        PORTD->ISFR = (1U << 11);
        force_measure = true;
    }
}

/* Configures GPIO clocks, LED, HC-SR04 pins, SW2 interrupt, and PIT timer */
static void init_hardware(void) {
    SIM->SCGC5 |= SIM_SCGC5_PORTC_MASK | SIM_SCGC5_PORTD_MASK;
    SIM->SCGC6 |= SIM_SCGC6_PIT_MASK;

    /* PTC9: Onboard Red LED (active-low output, initially OFF = 1) */
    PORTC->PCR[9] = PORT_PCR_MUX(1);
    GPIOC->PSOR = (1U << 9);
    GPIOC->PDDR |= (1U << 9);

    /* PTD2: HC-SR04 Trig (output, initially LOW = 0) */
    PORTD->PCR[2] = PORT_PCR_MUX(1);
    GPIOD->PCOR = (1U << 2);
    GPIOD->PDDR |= (1U << 2);

    /*Ai suggested a way to apply this, not directly sourced----------------------------------*/

    /* PTD3: HC-SR04 Echo (input with passive filter + both-edge IRQ = 0xB) */
    PORTD->PCR[3] = PORT_PCR_MUX(1) | PORT_PCR_PFE_MASK | PORT_PCR_IRQC(0xB);
    GPIOD->PDDR &= ~(1U << 3);

    /* PTD11: Onboard SW2 button (pull-up input + falling-edge IRQ = 0xA) */
    PORTD->PCR[11] = PORT_PCR_MUX(1) | PORT_PCR_PE_MASK | PORT_PCR_PS_MASK | PORT_PCR_IRQC(0xA);
    GPIOD->PDDR &= ~(1U << 11);
    /*---------------------------------------------------------------------------------------------------*/

    /*------------------------AI-Generated--------------------------*/

    /* PIT Channel 0: Free-running 32-bit countdown timer at 60 MHz bus clock */
    PIT->MCR = 0x00;
    PIT->CHANNEL[0].LDVAL = 0xFFFFFFFFU;
    PIT->CHANNEL[0].TCTRL = PIT_TCTRL_TEN_MASK;

    /*----------------------------------------------------------------*/

    NVIC_ClearPendingIRQ(PORTD_IRQn);
    NVIC_EnableIRQ(PORTD_IRQn);
}


/*-----------------------AI-Suggested-Code-Not-sourced-from-AI--------------------------*/

/* Sends a 12 us trigger pulse on PTD2 to initiate an ultrasonic burst */
static void trigger_ultrasonic(void) {
    echo_ready = false;
    GPIOD->PSOR = (1U << 2);
    SDK_DelayAtLeastUs(12U, CLOCK_GetFreq(kCLOCK_CoreSysClk));
    GPIOD->PCOR = (1U << 2);
}

/*----------------------------------------------------------------*/


/* Non-blocking UART0 command receiver ('r' = read, 'c' = clear, 's' = stats) */
static void poll_uart_commands(WasteResult_t *status) {
    uint8_t s1 = UART0->S1;

    /* Clear receiver overrun flag if multiple characters arrived during delay */
    if (s1 & UART_S1_OR_MASK) {
        (void)UART0->D;
        return;
    }

    if (s1 & UART_S1_RDRF_MASK) {
        char cmd = (char)UART0->D;
        if (cmd == 'r' || cmd == 'R') {
            force_measure = true;
            PRINTF("[CMD] Immediate reading requested.\r\n");
        } else if (cmd == 'c' || cmd == 'C') {

            GPIOC->PSOR = (1U << 9);

            status->sample_count = 0;
            status->peak_fill_pct = 0;
            PRINTF("[CMD] Alert LED cleared and session stats reset.\r\n");
        } else if (cmd == 's' || cmd == 'S') {
            PRINTF("[STATS] Samples: %u | Peak Fill: %u%% | Threshold: %u%%\r\n",
                   status->sample_count,
                   status->peak_fill_pct,
                   status->threshold_pct);
        }
    }
}

int main(void) {

    BOARD_InitBootPins();
    BOARD_InitBootClocks();
    BOARD_InitDebugConsole(); /* Configures UART0 on PTB16/PTB17 at 115200 baud */
    init_hardware();

    const uint32_t EMPTY_BIN_CM = 20U;
    const uint32_t FULL_BUFFER_CM = 4U;
    uint32_t tick_history[5] = {0};
    WasteResult_t status = {0, 0, 0, 80U, 0, 0};

    PRINTF("Smart Mini-Bin Monitor Ready.\r\n");
    PRINTF("Commands: 'r' or SW2 = Read Now | 'c' = Clear/Reset | 's' = Stats\r\n");

    while (1) {



    	/*------------------------AI-Generated-code--------------------------*/

        /* Wait if HC-SR04 is still holding Echo HIGH from a missed reflection */
        if (GPIOD->PDIR & (1U << 3)) {
            SDK_DelayAtLeastUs(150000U, CLOCK_GetFreq(kCLOCK_CoreSysClk));
        }

        trigger_ultrasonic();
        SDK_DelayAtLeastUs(60000U, CLOCK_GetFreq(kCLOCK_CoreSysClk)); /* 60 ms echo window */

        /*----------------------------------------------------------------*/

        if (echo_ready) {
            uint32_t median_ticks = filter_echo_ticks(echo_elapsed_ticks,
                                                      tick_history,
                                                      status.sample_count);

            process_waste_level(median_ticks, EMPTY_BIN_CM, FULL_BUFFER_CM, &status);

            if (status.alert_level == 2U) {
                GPIOC->PCOR = (1U << 9); /* Red LED ON */
            } else {
                GPIOC->PSOR = (1U << 9); /* Red LED OFF */

            }

            const char *state_str = (status.alert_level == 2U) ? "FULL - EMPTY BIN" :
                                    (status.alert_level == 1U) ? "HALF-FULL" : "OK";

            PRINTF("Dist: %u cm | Fill: %u%% | Status: %s\r\n",
                   status.distance_cm,
                   status.fill_pct,
                   state_str);
        } else {
            PRINTF("No echo detected (angled target or out of range)\r\n");
        }

        /*------------------------AI-Generated code--------------------------*/

        /* 500 ms interval split into 10 ms slices so UART commands & SW2 respond immediately */
        force_measure = false;
        for (uint32_t i = 0; i < 50U; i++) {
            poll_uart_commands(&status);
            if (force_measure) {
                break;
            }
            SDK_DelayAtLeastUs(10000U, CLOCK_GetFreq(kCLOCK_CoreSysClk));
        }
    }
}

		/*----------------------------------------------------------------*/

/*AI Decleration*/

//AI generated code was used in various snippets of the code and has been marked accordingly
//
//Some snippets were written with knowledge gained from looking for help from Ai but not directly sourced
