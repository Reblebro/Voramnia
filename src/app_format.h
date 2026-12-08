#ifndef VORAMNIA_APP_FORMAT_H
#define VORAMNIA_APP_FORMAT_H
#include <stddef.h>
#include <stdint.h>
/* Recognition of a limited header profile only. Never authorizes execution. */
enum app_format { APP_UNKNOWN, APP_ELF64_X86_64_HEADER, APP_PE64_X86_64_HEADER };
enum app_format app_identify_header(const unsigned char *data,size_t size);
#endif
