.syntax unified
    .cpu cortex-m4
    .thumb

    .text
    .global filter_echo_ticks
    .type filter_echo_ticks, %function
    .global process_waste_level
    .type process_waste_level, %function

/*
- uint32_t filter_echo_ticks(uint32_t new_tick,
-                            uint32_t *history_buf,
-                            uint32_t sample_count);
 *
- Updates a 5-element circular/shift history buffer with new_tick,
- copies the 5 samples to an 8-byte aligned stack scratch array,
- sorts them in ascending order, and returns the median (index 2).
 */

 /*-----------------------------------------The-following-code-was-generated-by-AI-------------------------------------------------------------*/
filter_echo_ticks:
    PUSH    {r4-r7, lr}
    SUB     sp, sp, #28             /* 20 bytes pushed + 28 = 48 bytes (8-byte aligned) */

    CMP     r2, #0                  /* Check if this is the very first sample */
    BNE     shift_history
    MOVS    r4, #0                  /* Seed all 5 slots with new_tick on first reading */

/*array initiallization code*/
init_fill_loop:
    CMP     r4, #5
    BGE     copy_to_temp
    STR     r0, [r1, r4, LSL #2]
    ADDS    r4, r4, #1
    B       init_fill_loop

shift_history:
    LDR     r4, [r1, #12]           /* history[4] = history[3] */
    STR     r4, [r1, #16]
    LDR     r4, [r1, #8]            /* history[3] = history[2] */
    STR     r4, [r1, #12]
    LDR     r4, [r1, #4]            /* history[2] = history[1] */
    STR     r4, [r1, #8]
    LDR     r4, [r1, #0]            /* history[1] = history[0] */
    STR     r4, [r1, #4]
    STR     r0, [r1, #0]            /* history[0] = new_tick */

copy_to_temp:
    MOVS    r4, #0

copy_loop:
    CMP     r4, #5
    BGE     sort_start
    LDR     r5, [r1, r4, LSL #2]
    STR     r5, [sp, r4, LSL #2]
    ADDS    r4, r4, #1
    B       copy_loop

/*Bubble sort code*/
sort_start:
    MOVS    r4, #0                  /* Outer loop index i = 0 */

outer_loop:
    CMP     r4, #4
    BGE     sort_done
    MOVS    r5, #0                  /* Inner loop index j = 0 */
    RSB     r6, r4, #4              /* Inner limit = 4 - i */

inner_loop:
    CMP     r5, r6
    BGE     next_outer
    ADD     r7, sp, r5, LSL #2      /* r7 = &temp[j] */
    LDR     r2, [r7, #0]            /* r2 = temp[j] */
    LDR     r3, [r7, #4]            /* r3 = temp[j + 1] */
    CMP     r2, r3
    BLS     no_swap                 /* Keep order if temp[j] <= temp[j + 1] */
    STR     r3, [r7, #0]            /* Swap temp[j] and temp[j + 1] */
    STR     r2, [r7, #4]

no_swap:
    ADDS    r5, r5, #1
    B       inner_loop

next_outer:
    ADDS    r4, r4, #1
    B       outer_loop

sort_done:
    LDR     r0, [sp, #8]            /* Return median element temp[2] in r0 */
    ADD     sp, sp, #28
    POP     {r4-r7, pc}
/*-----------------------------------------------------------------------------------------------------------------*/

/*
- void process_waste_level(uint32_t filtered_ticks,
-                          uint32_t empty_cm,
-                          uint32_t full_buffer_cm,
-                          WasteResult_t *out);
 *
- Bus clock = 60 MHz -> 60 ticks/us.
- HC-SR04 scale = 58 us/cm -> 58 * 60 = 3480 ticks/cm.
 */
process_waste_level:
    PUSH    {r4-r7, lr}

    /* 1. Convert filtered PIT ticks to distance in cm */
    LDR     r4, =3480
    UDIV    r4, r0, r4              /* r4 = distance_cm */

    /* Clamp distance_cm to [full_buffer_cm, empty_cm] */
    CMP     r4, r1                  /* distance_cm vs empty_cm */
    IT      HI
    MOVHI   r4, r1                  /* cap at empty_cm (0% full) */

    CMP     r4, r2                  /* distance_cm vs full_buffer_cm */
    IT      LO
    MOVLO   r4, r2                  /* floor at full_buffer_cm (100% full) */

    /* 2. Calculate fill percentage: ((empty_cm - distance_cm) * 100) / (empty_cm - full_buffer_cm) */
    SUB     r5, r1, r4              /* r5 = waste height (cm) */
    MOVS    r6, #100
    MUL     r5, r5, r6              /* r5 = waste height * 100 */
    SUB     r6, r1, r2              /* r6 = usable bin height (cm) */
    CMP     r6, #0                  /* prevent divide-by-zero */
    BEQ     calc_zero
    UDIV    r5, r5, r6              /* r5 = fill_pct (0 to 100) */
    B       eval_warning

calc_zero:
    MOVS    r5, #0

eval_warning:
    /* 3. Three-tier warning decision logic: 0 = OK, 1 = HALF-FULL, 2 = FULL */
    LDR     r7, [r3, #12]           /* load out->threshold_pct (e.g., 80) */
    CMP     r5, r7                  /* compare fill_pct with threshold_pct */
    BHS     set_full
    CMP     r5, #50                 /* compare fill_pct with 50% warning mark */
    BHS     set_warn
    MOVS    r6, #0                  /* alert_level = 0 (OK) */
    B       update_stats

set_warn:
    MOVS    r6, #1                  /* alert_level = 1 (HALF-FULL WARNING) */
    B       update_stats

set_full:
    MOVS    r6, #2                  /* alert_level = 2 (FULL ALERT) */

update_stats:
    /* 4. Update running sample count and peak fill percentage */
    LDR     r7, [r3, #16]           /* load out->sample_count */
    ADDS    r7, r7, #1              /* sample_count++ */
    STR     r7, [r3, #16]

    LDR     r7, [r3, #20]           /* load out->peak_fill_pct */
    CMP     r5, r7                  /* compare current fill_pct vs peak_fill_pct */
    IT      HI
    MOVHI   r7, r5                  /* update peak if current > peak */
    STR     r7, [r3, #20]

    /* Write results back to C struct */
    STR     r4, [r3, #0]            /* out->distance_cm */
    STR     r5, [r3, #4]            /* out->fill_pct */
    STR     r6, [r3, #8]            /* out->alert_level */

    POP     {r4-r7, pc}

/*-------------------------------AI--Declaeration-----------------------------*/

/*AI was used to generate comments for this file.*/
/*Only section 21 to 93 was generated by AI*/
