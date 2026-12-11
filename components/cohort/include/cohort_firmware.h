#pragma once

#include "cohort.h"

typedef struct {
    char node;
    const char *config_json;
    const char *events_json;
} cohort_demo;

void cohort_run_firmware(const cohort_protocol *protocol, const cohort_demo *demos, size_t count);
