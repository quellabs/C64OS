/*
 * Reading and writing little-endian values in bytes, as on-disk structures
 * store them (the FAT32 boot sector and directory entries, the MBR and GPT
 * partition tables). Byte by byte, so the bytes need no alignment.
 */
#ifndef SIXTYFOUR_LIB_BYTES_H
#define SIXTYFOUR_LIB_BYTES_H

#include <stdint.h>

/**
 * Reads a little-endian 16-bit value.
 *
 * @param p  the first byte
 * @return   the value
 */
static inline uint16_t get16(const uint8_t *p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

/**
 * Reads a little-endian 32-bit value.
 *
 * @param p  the first byte
 * @return   the value
 */
static inline uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/**
 * Reads a little-endian 64-bit value.
 *
 * @param p  the first byte
 * @return   the value
 */
static inline uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32;
}

/**
 * Writes a little-endian 16-bit value.
 *
 * @param p      the first byte
 * @param value  the value
 */
static inline void put16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

/**
 * Writes a little-endian 32-bit value.
 *
 * @param p      the first byte
 * @param value  the value
 */
static inline void put32(uint8_t *p, uint32_t value) {
    put16(p, (uint16_t)value);
    put16(p + 2, (uint16_t)(value >> 16));
}

#endif
