#ifndef SCPI_COMMANDS_H
#define SCPI_COMMANDS_H

#include "scpi/scpi.h"

extern const scpi_command_t scpi_commands[];
extern const scpi_unit_def_t scpi_meter_units[];

/** Reflect libscpi's registers in the instrument's shared status byte. */
void scpi_engine_sync_status(scpi_t *context);

#endif
