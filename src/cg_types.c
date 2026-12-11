/* SPDX-License-Identifier: MIT */
#include "cg_types.h"

static const char *const dev_names[CG_NUM_DEVICES] = {
    "vaccine_fridge", "blood_fridge", "incubator", "oxygen"
};
static const char *const dev_labels[CG_NUM_DEVICES] = {
    "Vaccine fridge", "Blood fridge", "Newborn incubator", "Oxygen concentrator"
};
static const char *const load_names[CG_NUM_LOADS] = {
    "guardian", "oxygen", "incubator", "vaccine_fridge", "blood_fridge",
    "delivery_lights", "sterilizer", "office", "cooling"
};
static const char *const load_labels[CG_NUM_LOADS] = {
    "Guardian controller", "Oxygen concentrator", "Newborn incubator",
    "Vaccine fridge", "Blood fridge", "Delivery room lights",
    "Sterilizer", "Office computer", "Fans/cooling"
};
static const char *const tier_names[] = {
    "life-support", "cold-chain", "clinical", "support", "comfort"
};

const char *cg_device_name(cg_device_id d)
{ return (unsigned)d < CG_NUM_DEVICES ? dev_names[d] : "?"; }
const char *cg_device_label(cg_device_id d)
{ return (unsigned)d < CG_NUM_DEVICES ? dev_labels[d] : "?"; }
const char *cg_load_name(cg_load_id l)
{ return (unsigned)l < CG_NUM_LOADS ? load_names[l] : "?"; }
const char *cg_load_label(cg_load_id l)
{ return (unsigned)l < CG_NUM_LOADS ? load_labels[l] : "?"; }
const char *cg_tier_name(cg_tier t)
{ return (unsigned)t <= TIER_COMFORT ? tier_names[t] : "?"; }
