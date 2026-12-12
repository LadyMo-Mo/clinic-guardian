/*
 * Clinic Guardian - shared types.
 *
 * Everything the simulator, the safety brain and the power manager agree on
 * lives here, so later layers (medicine store, district network, dashboards)
 * can reuse the same vocabulary.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_TYPES_H
#define CG_TYPES_H

#include <stdint.h>

/* ---------- Equipment we guard ---------------------------------------- */

typedef enum {
    DEV_VACCINE_FRIDGE = 0,
    DEV_BLOOD_FRIDGE,
    DEV_INCUBATOR,
    DEV_OXYGEN,
    CG_NUM_DEVICES
} cg_device_id;

/* ---------- Electrical loads the power manager can switch ------------- */

typedef enum {
    LOAD_GUARDIAN = 0,     /* this controller + its comms: never shed      */
    LOAD_OXYGEN,           /* oxygen concentrator                          */
    LOAD_INCUBATOR,        /* newborn incubator                            */
    LOAD_VACCINE_FRIDGE,   /* vaccine fridge                               */
    LOAD_BLOOD_FRIDGE,     /* blood bank fridge                            */
    LOAD_DELIVERY_LIGHTS,  /* delivery room / ward lighting                */
    LOAD_STERILIZER,       /* autoclave                                    */
    LOAD_OFFICE,           /* records computer, printer                    */
    LOAD_COOLING,          /* fans / air conditioning                      */
    CG_NUM_LOADS
} cg_load_id;

/* Power tiers: lower number = more critical. */
typedef enum {
    TIER_LIFE_SUPPORT = 0, /* someone dies within minutes without it       */
    TIER_COLD_CHAIN   = 1, /* vaccines/blood spoil within hours            */
    TIER_CLINICAL     = 2, /* care is harder without it                    */
    TIER_SUPPORT      = 3, /* can wait until the grid is back              */
    TIER_COMFORT      = 4
} cg_tier;

/* ---------- One sensor frame (simulator -> brain) --------------------- */

typedef struct {
    float   temp_c;        /* chamber/air temperature (fridges, incubator) */
    float   o2_purity;     /* oxygen purity in % (concentrator only)       */
    float   o2_flow_lpm;   /* oxygen flow in litres per minute             */
    uint8_t door_open;     /* fridge door switch                            */
    uint8_t powered;       /* the device reports it has mains/inverter power*/
    uint8_t running;       /* compressor/heater/sieve actively running      */
    uint8_t sensor_ok;     /* 0 = probe disconnected or reading invalid     */
} cg_reading;

typedef struct {
    uint8_t grid_ok;       /* utility grid present                          */
    float   battery_soc;   /* state of charge, 0..1                         */
    float   battery_wh;    /* usable energy left in the battery bank        */
    float   solar_w;       /* solar power available right now               */
    float   load_w;        /* total load being drawn right now              */
    float   grid_v;        /* grid voltage at the intake (0 when off)       */
    uint8_t grid_connected;/* the clinic is drawing from the grid right now */
} cg_power_status;

typedef struct {
    uint32_t        seq;            /* frame counter                        */
    uint32_t        sim_minute;     /* simulated minutes since start        */
    uint64_t        t_sampled_ns;   /* monotonic clock when frame was taken */
    cg_power_status power;
    cg_reading      dev[CG_NUM_DEVICES];
} cg_frame;

/* ---------- Brain -> plant commands (the reply to a frame) ------------ */

typedef struct {
    uint32_t seq;                   /* echo of the frame seq                */
    uint8_t  load_on[CG_NUM_LOADS]; /* 1 = supply power to this load        */
    uint8_t  grid_connect;          /* 0 = isolate the clinic from the grid  */
} cg_command;

/* ---------- Messages over the guardian channel ------------------------ */

typedef enum {
    CG_MSG_FRAME = 1,
    CG_MSG_QUIT  = 2
} cg_msg_type;

typedef struct {
    uint16_t type;                  /* cg_msg_type                          */
    uint16_t reserved;
    cg_frame frame;
} cg_msg;

const char *cg_device_name(cg_device_id d);
const char *cg_device_label(cg_device_id d);
const char *cg_load_name(cg_load_id l);
const char *cg_load_label(cg_load_id l);
const char *cg_tier_name(cg_tier t);

#endif
