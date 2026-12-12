#pragma once

#include "console.h"

void shell_run(void) __attribute__((noreturn));
void shell_execute_line(char *line);
void shell_execute_line_to(char *line, console_stream_t *out);
