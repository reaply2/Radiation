/* Included at the top of every file. CMake cannot define a macro with an argument. */
#define ASSIMP_INCLUDE(x) <x>
/* The real glib and libxml2 bring these along, and q3map2 relies on that. */
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
