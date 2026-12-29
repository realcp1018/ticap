#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Keep checks active in Release builds and report the failing expression to CTest.
#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)
