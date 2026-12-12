#ifndef OPTION_COMMANDS_H
#define OPTION_COMMANDS_H

#include <stdbool.h>

bool option_command_handle_common(unsigned char * cmdline, bool clear_display_on_default_colours);

/* Prints the OPTION LIST lines for the options handled above that persist. */
void option_print_common(void);

#endif
