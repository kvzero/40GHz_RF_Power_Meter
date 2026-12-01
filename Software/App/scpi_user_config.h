#ifndef SCPI_USER_CONFIG_H
#define SCPI_USER_CONFIG_H

#define SCPI_LINE_ENDING LINE_ENDING_LF
#define USE_FULL_ERROR_LIST 1
#define USE_DEVICE_DEPENDENT_ERROR_INFORMATION 0
#define USE_DEPRECATED_FUNCTIONS 0
#define USE_COMMAND_TAGS 0

#if defined(__CC_ARM)
/* ARMCC 5 lacks <strings.h>. Use the parser's built-in comparison. */
#undef HAVE_STRNCASECMP
#define HAVE_STRNCASECMP 0
#endif

#endif
