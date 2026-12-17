/* Forced include for the host build: /game/ paths -> the test game dir. */
#include <stdio.h>
FILE *host_fopen(const char *path, const char *mode);
#define fopen host_fopen
