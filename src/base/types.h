// The sized types, with short names: the size of a value is part of what it means and of what
// it costs. Cells and counts on screen are s32, sizes and indices into memory u64, times f64 ms.
#ifndef REXTTY_TYPES_H
#define REXTTY_TYPES_H

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef float f32;
typedef double f64;

#define array_count(array) (sizeof(array) / sizeof((array)[0]))

#endif
