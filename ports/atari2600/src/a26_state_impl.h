/*
 * a26_state_impl.h - save states for the z26 core, from the variable table
 * that tools/gen_state.py writes into z26_state.inc (included from there).
 *
 * Format (little-endian):
 *   "A26STATE" | u32 version (1) | u32 cartridge CRC-32 | u32 record count
 *   records: u8 name length | name | u32 size | u32 kind | size bytes
 * Pointers (kind 1) are stored as signed 64-bit offsets from a26_vars, so a
 * state loads into a build that sits at another address. Unknown records
 * and records whose size changed are skipped (logged), so states survive
 * small engine updates; a different cartridge is rejected.
 *
 * Part of the GPL-2.0 Atari 2600 engine (ports/atari2600).
 */
#define A26_STATE_VERSION 1u

static size_t a26_rec_size(const struct a26_var *v) { return 1 + strlen(v->name) + 8 + v->size; }

size_t a26_state_size(void)
{
    size_t n = 8 + 12;
    for (size_t i = 0; i < A26_NVARS; i++) n += a26_rec_size(&a26_vars[i]);
    return n;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

size_t a26_state_save(void *buf, size_t cap)
{
    if (cap < a26_state_size()) return 0;
    uint8_t *p = buf;
    const uintptr_t anchor = (uintptr_t)&a26_vars;
    memcpy(p, "A26STATE", 8); p += 8;
    put32(p, A26_STATE_VERSION); put32(p + 4, crc); put32(p + 8, (uint32_t)A26_NVARS); p += 12;
    for (size_t i = 0; i < A26_NVARS; i++) {
        const struct a26_var *v = &a26_vars[i];
        size_t nl = strlen(v->name);
        *p++ = (uint8_t)nl;
        memcpy(p, v->name, nl); p += nl;
        put32(p, v->size); put32(p + 4, v->kind); p += 8;
        if (v->kind == A26_ST_PTR) {
            for (uint32_t o = 0; o + sizeof(void *) <= v->size; o += sizeof(void *)) {
                uintptr_t ptr;
                memcpy(&ptr, (uint8_t *)v->addr + o, sizeof ptr);
                int64_t off = ptr ? (int64_t)(ptr - anchor) : INT64_MIN;
                memcpy(p + o, &off, sizeof off);
            }
        } else {
            memcpy(p, v->addr, v->size);
        }
        p += v->size;
    }
    return (size_t)(p - (uint8_t *)buf);
}

int a26_state_load(const void *buf, size_t len)
{
    const uint8_t *p = buf, *end = p + len;
    const uintptr_t anchor = (uintptr_t)&a26_vars;
    if (len < 20 || memcmp(p, "A26STATE", 8)) return -1;
    if (get32(p + 8) != A26_STATE_VERSION) return -2;
    if (get32(p + 12) != crc) return -3;                  /* another cartridge */
    uint32_t count = get32(p + 16);
    p += 20;
    /* validate the whole file before touching the machine */
    const uint8_t *q = p;
    for (uint32_t r = 0; r < count; r++) {
        if (q >= end) return -4;
        size_t nl = *q++;
        if ((size_t)(end - q) < nl + 8) return -4;
        uint32_t sz = get32(q + nl);
        q += nl + 8;
        if ((size_t)(end - q) < sz) return -4;
        q += sz;
    }
    int skipped = 0;
    for (uint32_t r = 0; r < count; r++) {
        size_t nl = *p++;
        char name[256];
        memcpy(name, p, nl); name[nl] = 0;
        uint32_t sz = get32(p + nl), kind = get32(p + nl + 4);
        p += nl + 8;
        const struct a26_var *v = NULL;
        for (size_t i = 0; i < A26_NVARS; i++)
            if (!strcmp(a26_vars[i].name, name)) { v = &a26_vars[i]; break; }
        if (!v || v->size != sz || v->kind != kind) { skipped++; p += sz; continue; }
        if (kind == A26_ST_PTR) {
            for (uint32_t o = 0; o + sizeof(void *) <= sz; o += sizeof(void *)) {
                int64_t off;
                memcpy(&off, p + o, sizeof off);
                uintptr_t ptr = off == INT64_MIN ? 0 : anchor + (uintptr_t)off;
                memcpy((uint8_t *)v->addr + o, &ptr, sizeof ptr);
            }
        } else {
            memcpy(v->addr, p, sz);
        }
        p += sz;
    }
    if (skipped) a26_log("a26: state: %d records skipped (engine changed)", skipped);
    return 0;
}
