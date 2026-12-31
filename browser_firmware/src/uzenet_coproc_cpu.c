#if defined(__XTENSA__) && !defined(__clang__)
#pragma GCC optimize ("Os,no-inline-small-functions,no-inline-functions-called-once")
#endif
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "uzenet_coproc.h"
#include <stddef.h>
#include <string.h>

/* Portable C reference implementations remain intact below for cuzebox-ex,
 * ESP32-C3, and host tests/sanitizers. On ESP8266 Xtensa LX106, dispatch hot
 * 6502/Z80 ALU & shift routines to pure-leaf assembly in un_coproc_asm_xtensa.S
 * (verified bit-exact against C by tools/check_xtensa_asm.py). */
#if defined(CONFIG_IDF_TARGET_ESP8266) && defined(__XTENSA__) && !defined(UN_COPROC_C_REF)
#  define UN_COPROC_CPU_XTENSA_ASM 1
extern void    un_asm_p65_adc(coproc_6502_t *c, uint8_t m);
extern void    un_asm_p65_sbc(coproc_6502_t *c, uint8_t m);
extern void    un_asm_p65_cmp(coproc_6502_t *c, uint8_t reg, uint8_t m);
extern void    un_asm_p65_bit(coproc_6502_t *c, uint8_t a, uint8_t v);
extern void    un_asm_p65_alu_rd(coproc_6502_t *c, uint8_t op, uint8_t m);
extern void    un_asm_p65_set_zn(coproc_6502_t *c, uint8_t v);
extern uint8_t un_asm_p65_rmw(coproc_6502_t *c, uint8_t op, uint8_t v);
extern uint32_t un_asm_p65_huc_cyc(uint8_t op, uint32_t cyc);
extern void    un_asm_z80_alu(coproc_z80_t *c, uint8_t op, uint8_t v);
extern uint8_t un_asm_z80_inc8(coproc_z80_t *c, uint8_t v);
extern uint8_t un_asm_z80_dec8(coproc_z80_t *c, uint8_t v);
extern uint8_t un_asm_z80_cb_shift(coproc_z80_t *c, uint8_t y, uint8_t v);
extern uint8_t un_asm_z80_cc(const coproc_z80_t *c, uint8_t y);
extern uint16_t un_asm_z80_rd_rp(const coproc_z80_t *c, uint8_t p);
extern void    un_asm_z80_wr_rp(coproc_z80_t *c, uint8_t p, uint16_t v);
extern void    un_asm_z80_daa(coproc_z80_t *c);
extern void    un_asm_z80_set_szp(coproc_z80_t *c, uint8_t v);
extern uint16_t un_asm_z80_add16(coproc_z80_t *c, uint16_t a, uint16_t b, uint32_t mode);
extern void    un_asm_z80_rot_a(coproc_z80_t *c, uint8_t idx);
extern uint16_t un_asm_z80_add_sp(coproc_z80_t *c, int8_t d);
extern uint8_t un_asm_z80_rd_reg(const coproc_z80_t *c, uint8_t idx);
extern void    un_asm_z80_wr_reg(coproc_z80_t *c, uint8_t idx, uint8_t v);
extern void    un_asm_z80_bit(coproc_z80_t *c, uint8_t y, uint8_t v);
extern uint8_t un_asm_z80_ed_rot(coproc_z80_t *c, uint8_t m, uint32_t is_rld);
extern uint8_t un_asm_z80_cpi_flags(coproc_z80_t *c, uint8_t m, uint16_t bc);
extern uint16_t un_asm_cp16_addsub(coproc_cp1610_t *c, uint16_t a, uint16_t b, uint32_t is_sub);
extern int     un_asm_cp16_cond(uint8_t flags, uint8_t cc);
extern uint32_t un_asm_cp16_shift(coproc_cp1610_t *c, uint32_t op);
extern uint8_t un_asm_m09_add8(coproc_6809_t *c, uint8_t a, uint8_t b, uint8_t cin);
extern uint8_t un_asm_m09_sub8(coproc_6809_t *c, uint8_t a, uint8_t b, uint8_t cin);
extern uint16_t un_asm_m09_addsub16(coproc_6809_t *c, uint16_t a, uint16_t b, uint32_t is_sub);
extern uint8_t un_asm_m09_unary(coproc_6809_t *c, uint8_t low, uint8_t v, int *write_back);
extern int     un_asm_m09_cond(uint8_t cc, uint8_t code);
extern void    un_asm_m09_daa(coproc_6809_t *c);
extern uint16_t un_asm_m09_tfr_get(const coproc_6809_t *c, uint8_t code);
extern void    un_asm_m09_tfr_set(coproc_6809_t *c, uint8_t code, uint16_t v);
_Static_assert(offsetof(coproc_6809_t, a) == 0 && offsetof(coproc_6809_t, b) == 1 &&
               offsetof(coproc_6809_t, dp) == 2 && offsetof(coproc_6809_t, cc) == 3 &&
               offsetof(coproc_6809_t, x) == 4 && offsetof(coproc_6809_t, y) == 6 &&
               offsetof(coproc_6809_t, u) == 8 && offsetof(coproc_6809_t, s) == 10 &&
               offsetof(coproc_6809_t, pc) == 12 && offsetof(coproc_6809_t, nmi_armed) == 17,
               "un_asm_m09_* expect packed coproc_6809_t layout");
_Static_assert(offsetof(coproc_cp1610_t, r) == 0 && offsetof(coproc_cp1610_t, flags) == 16,
               "un_asm_cp16_* expect r@0, flags@16");
_Static_assert(offsetof(coproc_6502_t, a) == 0 && offsetof(coproc_6502_t, p) == 4,
               "un_asm_p65_adc/sbc expect a@0, p@4");
_Static_assert(offsetof(coproc_z80_t, a) == 0 && offsetof(coproc_z80_t, f) == 1 &&
               offsetof(coproc_z80_t, b) == 2 && offsetof(coproc_z80_t, c) == 3 &&
               offsetof(coproc_z80_t, d) == 4 && offsetof(coproc_z80_t, e) == 5 &&
               offsetof(coproc_z80_t, h) == 6 && offsetof(coproc_z80_t, l) == 7 &&
               offsetof(coproc_z80_t, sp) == 20 && offsetof(coproc_z80_t, sm83_mode) == 33,
               "un_asm_z80_* expect a@0, f@1, b..l@2..7, sp@20, sm83_mode@33");
#endif

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB

/* =========================================================================
 * 4 KiB Banked / Demand-Paged Memory Layer (flat or FLASH / HOST backing)
 * ========================================================================= */
void coproc_pager_reset(coproc_pager_t *pg, uint8_t mode, uint8_t num_frames,
                        uint16_t page_count, uint16_t ram_pages, uint32_t flash_base) {
    memset(pg, 0, sizeof(*pg));
    pg->mode = mode;
    pg->num_frames = (num_frames > COPROC_MAX_PAGE_CACHE) ? COPROC_MAX_PAGE_CACHE : num_frames;
    pg->page_count = page_count;
    pg->ram_pages = ram_pages;
    pg->flash_base = flash_base;
    for (uint8_t i = 0; i < COPROC_MAX_PAGE_CACHE; i++) pg->frame_vpage[i] = 0xFFFFu;
}

static int pager_pick_frame(coproc_pager_t *pg, uint16_t vpage) {
    int best = -1;
    uint32_t best_age = 0xFFFFFFFFu;
    if (vpage < pg->ram_pages && vpage < pg->num_frames) return (int)vpage;
    for (uint8_t i = 0; i < pg->num_frames; i++) {
        if (pg->frame_valid[i] && pg->frame_vpage[i] < pg->ram_pages) continue;
        if (!pg->frame_valid[i]) return (int)i;
        if (pg->frame_age[i] < best_age) { best_age = pg->frame_age[i]; best = (int)i; }
    }
    return (best >= 0) ? best : 0;
}

int coproc_pager_map_for_load(coproc_pager_t *pg, uint8_t *mem, uint32_t mem_sz,
                              uint16_t vpage, uint32_t *out_frame_off) {
    if (!pg || pg->mode == COPROC_PAGER_OFF || pg->num_frames == 0) return -1;
    if ((uint32_t)pg->num_frames * COPROC_PAGE_SIZE > mem_sz) return -1;
    if (pg->page_count && vpage >= pg->page_count) return -1;
    int f = -1;
    for (uint8_t i = 0; i < pg->num_frames; i++) {
        if (pg->frame_valid[i] && pg->frame_vpage[i] == vpage) { f = (int)i; break; }
    }
    if (f < 0) {
        f = pager_pick_frame(pg, vpage);
        memset(mem + (uint32_t)f * COPROC_PAGE_SIZE, 0, COPROC_PAGE_SIZE);
    }
    pg->tick++;
    pg->frame_vpage[f] = vpage;
    pg->frame_age[f] = pg->tick;
    pg->frame_valid[f] = 1;
    pg->frame_dirty[f] = 0;
    if (pg->page_miss && pg->fault_page == vpage) pg->page_miss = 0;
    if (out_frame_off) *out_frame_off = (uint32_t)f * COPROC_PAGE_SIZE;
    return f;
}

static inline uint32_t bus_canon_addr(const coproc_cpu_bus_t *b, uint32_t addr) {
    const coproc_cpu_ext_t *ext = b ? b->ext : NULL;
    if (ext && ext->addr_map_count) {
        uint16_t a16 = (uint16_t)addr;
        for (uint8_t i = 0; i < ext->addr_map_count && i < COPROC_MAX_ADDR_MAP_RULES; i++) {
            const coproc_addr_map_rule_t *r = &ext->addr_map[i];
            if ((a16 & r->mask) == r->match) {
                return (uint32_t)(r->base | (a16 & r->keep_mask));
            }
        }
    }
    return addr;
}

static uint8_t *flash_cache_fetch(coproc_cpu_bus_t *bus, coproc_cpu_ext_t *ext, uint32_t foff) {
    uint32_t blk = foff >> COPROC_FCACHE_LINE_SHIFT;
    uint16_t boff = (uint16_t)(foff & (COPROC_FCACHE_LINE_SIZE - 1u));
    uint8_t last = ext->flash_cache_last_slot & (COPROC_FCACHE_LINES - 1u);
    if ((ext->flash_cache_valid_mask & (uint16_t)(1u << last)) &&
        ext->flash_cache_tag[last] == blk) {
        return &ext->flash_cache[((uint32_t)last << COPROC_FCACHE_LINE_SHIFT) + boff];
    }
    uint8_t set = (uint8_t)(blk & (COPROC_FCACHE_SETS - 1u));
    uint8_t base = (uint8_t)(set * COPROC_FCACHE_WAYS);
    uint8_t invalid_slot = 0xFFu;
    for (uint8_t w = 0u; w < COPROC_FCACHE_WAYS; w++) {
        uint8_t s = (uint8_t)(base + w);
        if (ext->flash_cache_valid_mask & (uint16_t)(1u << s)) {
            if (ext->flash_cache_tag[s] == blk) {
                ext->flash_cache_last_slot = s;
                return &ext->flash_cache[((uint32_t)s << COPROC_FCACHE_LINE_SHIFT) + boff];
            }
        } else if (invalid_slot == 0xFFu) {
            invalid_slot = s;
        }
    }
    uint8_t victim = (invalid_slot != 0xFFu)
                   ? invalid_slot
                   : (uint8_t)(base + (ext->flash_cache_rr[set]++ & (COPROC_FCACHE_WAYS - 1u)));
    uint8_t *line = &ext->flash_cache[(uint32_t)victim << COPROC_FCACHE_LINE_SHIFT];
    if (bus->flash_read_fn(bus->plat_user, blk << COPROC_FCACHE_LINE_SHIFT,
                           line, COPROC_FCACHE_LINE_SIZE) != 0) {
        return NULL;
    }
    ext->flash_cache_tag[victim] = blk;
    ext->flash_cache_valid_mask |= (uint16_t)(1u << victim);
    ext->flash_cache_last_slot = victim;
    return &line[boff];
}

static uint8_t *bus_translate_ex(coproc_cpu_bus_t *bus, uint32_t addr, int is_write,
                                 int bypass_ro, uint8_t *out_fill) {
    if (out_fill) *out_fill = 0u;
    coproc_cpu_ext_t *ext = bus->ext;
    if (ext && ext->mem_map_enabled) {
        uint8_t vpage = (uint8_t)((addr >> COPROC_PAGE_SHIFT) & 0x0Fu);
        uint16_t off = (uint16_t)(addr & (COPROC_PAGE_SIZE - 1u));
        const coproc_mem_region_t *r = &ext->mem_map[vpage];
        uint16_t limit = r->limit_bytes ? r->limit_bytes : COPROC_PAGE_SIZE;
        uint16_t bank_page_off = 0u;
        if (bus->pager && bus->pager->bank_rule_count > 0u) {
            for (uint8_t i = 0; i < bus->pager->bank_rule_count && i < COPROC_MAX_BANK_RULES; i++) {
                const coproc_bank_rule_t *br = &bus->pager->bank_rules[i];
                if (!(br->flags & COPROC_BANK_FLAG_ENABLE) || br->win_pages == 0u) continue;
                uint16_t win_start = (uint16_t)(br->win_lo >> COPROC_PAGE_SHIFT);
                if (vpage >= win_start && vpage < (uint16_t)(win_start + br->win_pages)) {
                    bank_page_off = (uint16_t)(br->bank_base + br->cur_bank * br->win_pages + (vpage - win_start));
                    break;
                }
            }
        }
        if (out_fill) *out_fill = r->fill_byte;
        if (r->kind == COPROC_MAP_UNMAPPED || off >= limit) return NULL;
        if (r->kind == COPROC_MAP_ARENA_RW || r->kind == COPROC_MAP_ARENA_RO) {
            if (is_write && !bypass_ro && r->kind == COPROC_MAP_ARENA_RO) return NULL;
            if (!ext->slot_ptr_cb) return NULL;
            uint16_t ssz = 0;
            uint8_t *smem = ext->slot_ptr_cb(ext->cb_ctx, r->slot_id, &ssz);
            uint32_t boff = (uint32_t)r->slot_off + ((uint32_t)bank_page_off << COPROC_PAGE_SHIFT) + off;
            if (!smem || boff >= ssz) return NULL;
            return &smem[boff];
        }
        if (r->kind == COPROC_MAP_FLASH_RO) {
            if (is_write) return NULL;
            if (!ext->flash_cache || !bus->flash_read_fn) return NULL;
            uint16_t fpage = (uint16_t)(r->slot_off + bank_page_off);
            uint32_t foff = ((uint32_t)fpage << COPROC_PAGE_SHIFT) + off;
            return flash_cache_fetch(bus, ext, foff);
        }
        return NULL;
    }
    if (!bus->mem || bus->mem_sz == 0) return NULL;
    coproc_pager_t *pg = bus->pager;
    if (!pg || pg->mode == COPROC_PAGER_OFF) {
        uint32_t sz = bus->mem_sz;
        uint32_t idx = ((sz & (sz - 1u)) == 0u) ? (addr & (sz - 1u)) : (addr % sz);
        return &bus->mem[idx];
    }
    if (pg->page_miss) return NULL;
    if (pg->num_frames == 0u || (uint32_t)pg->num_frames * COPROC_PAGE_SIZE > bus->mem_sz) return NULL;
    uint16_t vpage = (uint16_t)(addr >> COPROC_PAGE_SHIFT);
    uint16_t off = (uint16_t)(addr & (COPROC_PAGE_SIZE - 1u));
    if (pg->bank_rule_count > 0u) {
        for (uint8_t i = 0; i < pg->bank_rule_count && i < COPROC_MAX_BANK_RULES; i++) {
            const coproc_bank_rule_t *r = &pg->bank_rules[i];
            if (!(r->flags & COPROC_BANK_FLAG_ENABLE) || r->win_pages == 0u) continue;
            uint16_t win_start = (uint16_t)(r->win_lo >> COPROC_PAGE_SHIFT);
            if (vpage >= win_start && vpage < (uint16_t)(win_start + r->win_pages)) {
                vpage = (uint16_t)(r->bank_base + r->cur_bank * r->win_pages + (vpage - win_start));
                break;
            }
        }
    }
    if (pg->page_count && vpage >= pg->page_count) vpage = (uint16_t)(vpage % pg->page_count);
    for (uint8_t i = 0; i < pg->num_frames; i++) {
        if (pg->frame_valid[i] && pg->frame_vpage[i] == vpage) {
            pg->tick++;
            pg->frame_age[i] = pg->tick;
            if (is_write) pg->frame_dirty[i] = 1;
            return &bus->mem[(uint32_t)i * COPROC_PAGE_SIZE + off];
        }
    }
    if (pg->mode == COPROC_PAGER_FLASH && bus->flash_read_fn) {
        int f = pager_pick_frame(pg, vpage);
        uint8_t *dst = &bus->mem[(uint32_t)f * COPROC_PAGE_SIZE];
        if (vpage < pg->ram_pages) {
            memset(dst, 0, COPROC_PAGE_SIZE);
        } else {
            uint32_t foff = pg->flash_base + (uint32_t)vpage * COPROC_PAGE_SIZE;
            if (bus->flash_read_fn(bus->plat_user, foff, dst, COPROC_PAGE_SIZE) != 0) {
                pg->page_miss = 1;
                pg->fault_page = vpage;
                return NULL;
            }
        }
        pg->tick++;
        pg->frame_vpage[f] = vpage;
        pg->frame_age[f] = pg->tick;
        pg->frame_valid[f] = 1;
        pg->frame_dirty[f] = (uint8_t)(is_write ? 1u : 0u);
        return &dst[off];
    }
    pg->page_miss = 1;
    pg->fault_page = vpage;
    return NULL;
}

static uint16_t io_hook_run_vm16(coproc_cpu_ext_t *ext, uint32_t addr, uint16_t val, uint32_t op) {
    if (!ext || !ext->vm_step_cb || !ext->slot_ptr_cb) return 0u;
    uint16_t dsz = 0;
    uint8_t *data = ext->slot_ptr_cb(ext->cb_ctx, ext->io_vm.data_slot, &dsz);
    if (!data || (uint32_t)ext->io_mbox_off + sizeof(coproc_io_vm_mbox_t) > dsz) return 0u;
    coproc_io_vm_mbox_t mb;
    mb.addr = addr;
    mb.val = val;
    mb.op = op;
    mb.total_cycles = ext->total_cycles;
    mb.ctl_flags = ext->io_irq_level ? 1u : 0u;
    mb.next_event_cyc = ext->io_next_event;
    memcpy(data + ext->io_mbox_off, &mb, sizeof(mb));
    if (!ext->io_vm_started) {
        memset(ext->io_vm.r, 0, sizeof(ext->io_vm.r));
        ext->io_vm.alu_flags = 0u;
        ext->io_vm.r[13] = ext->io_vm.stack_top;
        ext->io_vm.r[15] = ext->io_vm.entry_pc;
        ext->io_vm_started = 1u;
    }
    uint16_t steps = 0;
    uint8_t fault = 0;
    uint16_t slice_fuel = ext->io_fuel ? ext->io_fuel : 512u;
    uint8_t st = ext->vm_step_cb(ext->cb_ctx, &ext->io_vm, slice_fuel, &steps, &fault);
    for (uint8_t extra = 0; extra < 3u && st == COPROC_VM_STATUS_NO_FUEL; extra++) {
        st = ext->vm_step_cb(ext->cb_ctx, &ext->io_vm, slice_fuel, &steps, &fault);
    }
    if (st != COPROC_VM_STATUS_YIELDED) ext->io_vm_started = 0u;
    memcpy(&mb, data + ext->io_mbox_off, sizeof(mb));
    ext->io_irq_level = (mb.ctl_flags & 1u) ? 1u : 0u;
    if (mb.ctl_flags & 2u) ext->io_nmi_edge = 1u;
    ext->io_firq_level = (mb.ctl_flags & 16u) ? 1u : 0u;
    ext->io_next_event = mb.next_event_cyc;
    if (mb.ctl_flags & 8u) {
        ext->io_fast_fwd_until = mb.next_event_cyc;
    }
    if (mb.ctl_flags & 4u) {
        ext->stop_reason = COPROC_CPU_STATUS_IO_TRAP;
        ext->trap_addr = (uint16_t)addr;
        ext->trap_val = (uint8_t)(mb.ctl_flags >> 8);
    }
    return (uint16_t)(mb.val & 0xFFFFu);
}

static uint8_t io_hook_run_vm(coproc_cpu_ext_t *ext, uint32_t addr, uint8_t val, uint32_t op) {
    return (uint8_t)(io_hook_run_vm16(ext, addr, val, op) & 0xFFu);
}

uint8_t coproc_cpu_io_vm_invoke(coproc_cpu_ext_t *ext, uint32_t addr, uint8_t val, uint32_t op) {
    return io_hook_run_vm(ext, addr, val, op);
}

uint8_t coproc_cpu_bus_read(coproc_cpu_bus_t *bus, uint32_t addr) {
    addr = bus_canon_addr(bus, addr);
    uint8_t fill = 0u;
    uint8_t *p = bus_translate_ex(bus, addr, 0, 0, &fill);
    return p ? *p : fill;
}

void coproc_cpu_bus_write(coproc_cpu_bus_t *bus, uint32_t addr, uint8_t val, int bypass_ro) {
    addr = bus_canon_addr(bus, addr);
    uint8_t *p = bus_translate_ex(bus, addr, 1, bypass_ro, NULL);
    if (p) *p = val;
    coproc_cpu_ext_t *ext = bus->ext;
    if (ext && ext->watch_enabled && addr >= ext->watch_lo && addr < ext->watch_hi) {
        uint32_t bit = (addr - ext->watch_lo) >> ext->watch_shift;
        if (bit < 32u) ext->watch_dirty_mask |= (1u << bit);
    }
}

static uint8_t mmio_rd(const coproc_mmio_t *m, uint32_t off) {
    switch (off) {
        case 0: return (uint8_t)(m->pad0 & 0xFFu);
        case 1: return (uint8_t)(m->pad0 >> 8);
        case 2: return (uint8_t)(m->pad1 & 0xFFu);
        case 3: return (uint8_t)(m->pad1 >> 8);
        case 4: return (uint8_t)(m->frame_tick & 0xFFu);
        case 5: return (uint8_t)((m->frame_tick >> 8) & 0xFFu);
        case 6: return (uint8_t)((m->frame_tick >> 16) & 0xFFu);
        case 7: return (uint8_t)((m->frame_tick >> 24) & 0xFFu);
        case 8: return m->sfx_count;
        case 12: return m->fb_x;
        case 13: return m->fb_y;
        case 14: return m->fb_color;
        case 15: return m->fb_radius;
        default: return 0u;
    }
}

static void mmio_wr(coproc_mmio_t *m, uint32_t off, uint8_t v) {
    switch (off) {
        case 8:
            if (m->sfx_count < COPROC_MMIO_SFX_MAX) m->sfx_fifo[m->sfx_count++] = v;
            break;
        case 12: m->fb_x = v; break;
        case 13: m->fb_y = v; break;
        case 14: m->fb_color = v; break;
        case 15: m->fb_radius = v; break;
        case 16:
            if (m->fb_action) m->fb_action(m->fb_ctx, v, m->fb_x, m->fb_y, m->fb_color, m->fb_radius);
            break;
        default: break;
    }
}

static inline void mmio_log_push(coproc_mmio_t *m, uint16_t addr, uint8_t v) {
    if (m->log_count < COPROC_MMIO_LOG_CAP) {
        m->log_buf[m->log_count].addr = addr;
        m->log_buf[m->log_count].val = v;
        m->log_buf[m->log_count].reserved = 0u;
        m->log_count++;
    } else {
        m->log_dropped++;
    }
}

static inline int pager_apply_bank_rules(coproc_pager_t *pg, int allow_mem_map,
                                         uint32_t addr, uint8_t v, int is_write) {
    int swallow = 0;
    if (!pg || pg->bank_rule_count == 0u) return 0;
    if (pg->mode == COPROC_PAGER_OFF && !allow_mem_map) return 0;
    for (uint8_t i = 0; i < pg->bank_rule_count && i < COPROC_MAX_BANK_RULES; i++) {
        coproc_bank_rule_t *r = &pg->bank_rules[i];
        if (!(r->flags & COPROC_BANK_FLAG_ENABLE)) continue;
        if (!is_write && !(r->flags & COPROC_BANK_FLAG_ON_READ)) continue;
        if (addr >= r->wr_lo && addr <= r->wr_hi) {
            uint16_t raw = (r->flags & COPROC_BANK_FLAG_ADDR_IDX)
                         ? (uint16_t)(addr - r->wr_lo) : (uint16_t)v;
            uint16_t bank = (uint16_t)((raw >> r->val_shift) & r->bank_mask);
            if ((r->flags & COPROC_BANK_FLAG_ZERO_IS_1) && bank == 0u) bank = 1u;
            r->cur_bank = bank;
            if (is_write && (r->flags & COPROC_BANK_FLAG_SWALLOW_WR)) swallow = 1;
        }
    }
    return swallow;
}

static inline uint16_t beam_cur_line(const coproc_beam_state_t *bm) {
    if (!bm || !bm->cyc_per_line) return 0u;
    uint32_t flen = bm->lines_per_frame ? (uint32_t)bm->cyc_per_line * bm->lines_per_frame : 0u;
    uint32_t fc = flen ? (bm->beam_cyc % flen) : bm->beam_cyc;
    return (uint16_t)(fc / bm->cyc_per_line);
}

static inline uint16_t beam_cur_dot(const coproc_beam_state_t *bm) {
    if (!bm || !bm->cyc_per_line) return 0u;
    return (uint16_t)(bm->beam_cyc % bm->cyc_per_line);
}

static uint16_t beam_timer_eval(coproc_beam_timer_state_t *t, uint32_t now) {
    uint32_t mask = (t->cfg.flags & COPROC_BTMR_FLAG_16BIT) ? 0xFFFFu : 0xFFu;
    if (!t->active) return (uint16_t)(t->load_val & mask);
    uint32_t presc = t->cur_prescale ? t->cur_prescale : 1u;
    uint32_t elapsed = now - t->start_cyc;
    if (t->cfg.flags & COPROC_BTMR_FLAG_COUNT_UP) {
        uint32_t span = (mask + 1u - (uint32_t)(t->load_val & mask)) * presc;
        if (elapsed < span) return (uint16_t)((t->load_val + (elapsed / presc)) & mask);
        if (!t->expired) { t->stat |= t->cfg.stat_mask; t->expired = 1u; }
        if (t->cfg.flags & COPROC_BTMR_FLAG_AUTO_RELOAD) {
            uint32_t rem = (elapsed - span) % ((mask + 1u) * presc);
            return (uint16_t)((rem / presc) & mask);
        }
        return (uint16_t)mask;
    } else {
        uint32_t span = ((uint32_t)(t->load_val & mask) + 1u) * presc;
        if (elapsed < span) return (uint16_t)((t->load_val - (elapsed / presc)) & mask);
        if (!t->expired) { t->stat |= t->cfg.stat_mask; t->expired = 1u; }
        uint32_t over = elapsed - span;
        if (t->cfg.flags & COPROC_BTMR_FLAG_RIOT_UNDER) {
            return (uint16_t)((mask - (over & mask)) & mask);
        }
        if (t->cfg.flags & COPROC_BTMR_FLAG_AUTO_RELOAD) {
            uint32_t rspan = ((uint32_t)(t->load_val & mask) + 1u) * presc;
            uint32_t rem = over % (rspan ? rspan : 1u);
            return (uint16_t)((t->load_val - (rem / presc)) & mask);
        }
        return 0u;
    }
}

static void beam_timer_schedule(coproc_beam_timer_state_t *t, uint32_t now) {
    uint32_t mask = (t->cfg.flags & COPROC_BTMR_FLAG_16BIT) ? 0xFFFFu : 0xFFu;
    uint32_t presc = t->cur_prescale ? t->cur_prescale : 1u;
    t->start_cyc = now;
    t->expired = 0u;
    if (t->cfg.flags & COPROC_BTMR_FLAG_FIRE_IRQ) {
        uint32_t span = (t->cfg.flags & COPROC_BTMR_FLAG_COUNT_UP)
                      ? (mask + 1u - (uint32_t)(t->load_val & mask)) * presc
                      : ((uint32_t)(t->load_val & mask) + 1u) * presc;
        t->next_irq_cyc = now + span;
    } else {
        t->next_irq_cyc = 0xFFFFFFFFu;
    }
}

static int beam_mem_rd(coproc_beam_state_t *bm, uint32_t addr, uint8_t *out) {
    if (!bm || !bm->enabled) return 0;
    for (uint8_t i = 0; i < bm->timer_count && i < COPROC_BEAM_MAX_TIMERS; i++) {
        coproc_beam_timer_state_t *t = &bm->timers[i];
        if (!(t->cfg.flags & COPROC_BTMR_FLAG_ENABLE)) continue;
        if (addr == t->cfg.val_addr) {
            *out = (uint8_t)(beam_timer_eval(t, bm->beam_cyc) & 0xFFu);
            return 1;
        }
        if ((t->cfg.flags & COPROC_BTMR_FLAG_16BIT) && addr == (uint32_t)(t->cfg.val_addr + 1u)) {
            *out = (uint8_t)((beam_timer_eval(t, bm->beam_cyc) >> 8) & 0xFFu);
            return 1;
        }
        if (addr == t->cfg.stat_addr && t->cfg.stat_addr != 0xFFFFu) {
            (void)beam_timer_eval(t, bm->beam_cyc);
            *out = t->stat;
            if (t->cfg.flags & COPROC_BTMR_FLAG_CLR_ON_RD) t->stat &= (uint8_t)~t->cfg.stat_mask;
            return 1;
        }
    }
    if ((bm->flags & COPROC_BEAM_FLAG_BARRIER_EN) &&
        addr >= bm->barrier_lo && addr <= bm->barrier_hi) {
        if (!(bm->flags & COPROC_BEAM_FLAG_BARRIER_VBL) || beam_cur_line(bm) < bm->vblank_line) {
            if (bm->barrier_skip_once) {
                bm->barrier_skip_once = 0u;
                return 0; /* Let this resumed read fetch fresh value */
            }
            bm->barrier_skip_once = 1u;
            bm->sync_hit = 1u;
            return 2;
        }
    }
    return 0;
}

static int beam_mem_wr(coproc_beam_state_t *bm, uint32_t addr, uint8_t v) {
    if (!bm || !bm->enabled) return 0;
    for (uint8_t i = 0; i < bm->timer_count && i < COPROC_BEAM_MAX_TIMERS; i++) {
        coproc_beam_timer_state_t *t = &bm->timers[i];
        if (!(t->cfg.flags & COPROC_BTMR_FLAG_ENABLE)) continue;
        if ((t->cfg.flags & COPROC_BTMR_FLAG_LOAD_RANGE) &&
            addr >= t->cfg.load_lo && addr <= t->cfg.load_hi) {
            uint8_t idx = (uint8_t)((addr - t->cfg.load_lo) & 3u);
            t->cur_prescale = t->cfg.prescale_tab[idx] ? t->cfg.prescale_tab[idx] : 1u;
            t->load_val = v;
            t->stat &= (uint8_t)~t->cfg.stat_mask;
            t->active = 1u;
            beam_timer_schedule(t, bm->beam_cyc);
            return 1;
        }
        if (addr == t->cfg.val_addr) {
            t->load_val = (uint16_t)((t->load_val & 0xFF00u) | v);
            t->stat &= (uint8_t)~t->cfg.stat_mask;
            t->active = 1u;
            beam_timer_schedule(t, bm->beam_cyc);
            return 1;
        }
        if ((t->cfg.flags & COPROC_BTMR_FLAG_16BIT) && addr == (uint32_t)(t->cfg.val_addr + 1u)) {
            t->load_val = (uint16_t)((t->load_val & 0x00FFu) | ((uint16_t)v << 8));
            t->active = 1u;
            beam_timer_schedule(t, bm->beam_cyc);
            return 1;
        }
        if (t->cfg.ctrl_addr != 0xFFFFu && addr == t->cfg.ctrl_addr) {
            t->cur_prescale = t->cfg.prescale_tab[v & 3u] ? t->cfg.prescale_tab[v & 3u] : 1u;
            beam_timer_schedule(t, bm->beam_cyc);
            return 1;
        }
    }
    if ((bm->flags & COPROC_BEAM_FLAG_HALT_EOL) && addr == bm->halt_eol_addr && bm->cyc_per_line) {
        uint32_t rem = bm->cyc_per_line - (bm->beam_cyc % bm->cyc_per_line);
        bm->beam_cyc += rem;
        bm->eol_snapped = 1u;
        if (bm->ext_flags & COPROC_BEAM_EXT_SKIP_HALT) {
            return (bm->ext_flags & COPROC_BEAM_EXT_TAPE_SWALLOW) ? 1 : 0;
        }
    }
    if ((bm->flags & COPROC_BEAM_FLAG_TAPE_ENABLE) && bm->tape_ptr &&
        addr >= bm->tape_lo && addr <= bm->tape_hi) {
        if (bm->tape_count >= bm->tape_cap) {
            bm->tape_full = 1u;
            return 1;
        }
        uint16_t line = beam_cur_line(bm);
        uint16_t dot = beam_cur_dot(bm);
        uint16_t ld = (bm->cyc_per_line <= 128u)
                    ? (uint16_t)((line << 7) | (dot & 0x7Fu))
                    : (uint16_t)((line << 8) | (dot & 0xFFu));
        coproc_beam_event_t ev = { ld, (uint8_t)(addr - bm->tape_lo), v };
        memcpy(bm->tape_ptr + (uint32_t)bm->tape_count * sizeof(ev), &ev, sizeof(ev));
        bm->tape_count++;
        if (bm->ext_flags & COPROC_BEAM_EXT_TAPE_SWALLOW) return 1;
    }
    return 0;
}

static void beam_flush_to_vm(coproc_beam_state_t *bm, coproc_cpu_ext_t *ext, uint8_t reason) {
    if (!bm || !ext || ext->io_mode != COPROC_IO_HOOK_VM) return;
    if (bm->tape_ptr) {
        uint8_t *tbase = bm->tape_ptr - 4u;
        uint16_t fline = beam_cur_line(bm);
        memcpy(tbase, &bm->tape_count, 2u);
        memcpy(tbase + 2u, &fline, 2u);
    }
    (void)io_hook_run_vm(ext, bm->beam_cyc, reason, 4u);
    bm->tape_count = 0u;
    if (bm->tape_ptr) {
        uint8_t *tbase = bm->tape_ptr - 4u;
        uint16_t zero = 0u;
        memcpy(tbase, &zero, 2u);
    }
}

static void bus_prepare_fast(coproc_cpu_bus_t *b) {
    if (!b || !b->mem || b->mem_sz == 0u || b->beam != NULL ||
        (b->pager && b->pager->mode != COPROC_PAGER_OFF) ||
        (b->ext && (b->ext->mem_map_enabled || b->ext->addr_map_count != 0u))) {
        if (b) { b->fast_rd_lim = 0u; b->fast_wr_lim = 0u; }
        return;
    }
    uint32_t rlim = b->mem_sz;
    uint32_t wlim = b->mem_sz;
    const coproc_mmio_t *m = b->mmio;
    if (m) {
        if (m->enabled) {
            if (m->base < rlim) rlim = m->base;
            if (m->base < wlim) wlim = m->base;
        }
        if (m->apu_write && !(m->apu_mmio_flags & COPROC_APU_MMIO_Z80_IO)) {
            if (m->apu_mmio_lo < wlim) wlim = m->apu_mmio_lo;
        }
        if (m->log_enabled && m->log_buf && !(m->log_flags & COPROC_MMIO_LOG_Z80_IO)) {
            if (m->log_lo < wlim) wlim = m->log_lo;
            if ((m->log_flags & COPROC_MMIO_LOG_TRAP_READS) && m->log_lo < rlim)
                rlim = m->log_lo;
        }
    }
    const coproc_cpu_ext_t *ext = b->ext;
    if (ext) {
        if (ext->io_mode != COPROC_IO_HOOK_OFF && !(ext->io_flags & COPROC_IO_HOOK_FLAG_Z80_IO)) {
            if (ext->io_lo < rlim) rlim = ext->io_lo;
            if (ext->io_lo < wlim) wlim = ext->io_lo;
        }
        if (ext->watch_enabled && ext->watch_lo < wlim) {
            wlim = ext->watch_lo;
        }
    }
    b->fast_rd_lim = rlim;
    b->fast_wr_lim = wlim;
}

#if defined(__GNUC__) || defined(__clang__)
#define CPU_NOINLINE __attribute__((noinline))
#define CPU_LIKELY(x) __builtin_expect(!!(x), 1)
#else
#define CPU_NOINLINE
#define CPU_LIKELY(x) (x)
#endif

static CPU_NOINLINE uint8_t mem_rd_slow(coproc_cpu_bus_t *b, uint32_t addr);
static CPU_NOINLINE uint8_t mem_rd(coproc_cpu_bus_t *b, uint32_t addr) {
    if (CPU_LIKELY(addr < b->fast_rd_lim)) return b->mem[addr];
    return mem_rd_slow(b, addr);
}
static CPU_NOINLINE uint8_t mem_rd_slow(coproc_cpu_bus_t *b, uint32_t addr) {
    addr = bus_canon_addr(b, addr);
    coproc_mmio_t *m = b->mmio;
    if (m && m->enabled && addr >= m->base && addr < m->base + COPROC_MMIO_SIZE)
        return mmio_rd(m, addr - m->base);
    if (b->beam) {
        uint8_t bv = 0u;
        int br = beam_mem_rd(b->beam, addr, &bv);
        if (br == 1) return bv;
        if (br == 2) return 0u;
    }
    coproc_cpu_ext_t *ext = b->ext;
    if (ext && ext->io_mode != COPROC_IO_HOOK_OFF &&
        !(ext->io_flags & COPROC_IO_HOOK_FLAG_Z80_IO) &&
        addr >= ext->io_lo && addr <= ext->io_hi) {
        if (ext->io_mode == COPROC_IO_HOOK_TRAP) {
            if (ext->trap_reply_ready && ext->trap_reply_addr == (uint16_t)addr) {
                ext->trap_reply_ready = 0u;
                return ext->trap_reply_val;
            }
            ext->stop_reason = COPROC_CPU_STATUS_IO_READ;
            ext->trap_addr = (uint16_t)addr;
            return 0u;
        }
        if (ext->io_mode == COPROC_IO_HOOK_VM) {
            return io_hook_run_vm(ext, addr, 0u, 0u);
        }
    }
    uint8_t fill = 0u;
    uint8_t *p = bus_translate_ex(b, addr, 0, 0, &fill);
    uint8_t v = p ? *p : fill;
    if (m && m->log_enabled && m->log_buf &&
        (m->log_flags & COPROC_MMIO_LOG_TRAP_READS) &&
        !(m->log_flags & COPROC_MMIO_LOG_Z80_IO) &&
        addr >= m->log_lo && addr <= m->log_hi) {
        mmio_log_push(m, (uint16_t)addr, v);
    }
    pager_apply_bank_rules(b->pager, (ext && ext->mem_map_enabled) ? 1 : 0, addr, v, 0);
    return v;
}
static CPU_NOINLINE void mem_wr_slow(coproc_cpu_bus_t *b, uint32_t addr, uint8_t v);
static CPU_NOINLINE void mem_wr(coproc_cpu_bus_t *b, uint32_t addr, uint8_t v) {
    if (CPU_LIKELY(addr < b->fast_wr_lim)) { b->mem[addr] = v; return; }
    mem_wr_slow(b, addr, v);
}
static CPU_NOINLINE void mem_wr_slow(coproc_cpu_bus_t *b, uint32_t addr, uint8_t v) {
    addr = bus_canon_addr(b, addr);
    coproc_mmio_t *m = b->mmio;
    if (m && m->enabled && addr >= m->base && addr < m->base + COPROC_MMIO_SIZE) {
        mmio_wr(m, addr - m->base, v);
        return;
    }
    if (m && m->apu_write && !(m->apu_mmio_flags & COPROC_APU_MMIO_Z80_IO) &&
        addr >= m->apu_mmio_lo && addr <= m->apu_mmio_hi) {
        m->apu_write(m->apu_ctx, (uint16_t)addr, v);
        if (m->apu_mmio_flags & COPROC_APU_MMIO_SWALLOW) return;
    }
    coproc_cpu_ext_t *ext = b->ext;
    if (ext && ext->io_mode != COPROC_IO_HOOK_OFF &&
        !(ext->io_flags & COPROC_IO_HOOK_FLAG_Z80_IO) &&
        addr >= ext->io_lo && addr <= ext->io_hi) {
        if (m && m->log_enabled && m->log_buf &&
            !(m->log_flags & COPROC_MMIO_LOG_Z80_IO) &&
            addr >= m->log_lo && addr <= m->log_hi) {
            mmio_log_push(m, (uint16_t)addr, v);
        }
        if (ext->io_mode == COPROC_IO_HOOK_TRAP) {
            ext->stop_reason = COPROC_CPU_STATUS_IO_WRITE;
            ext->trap_addr = (uint16_t)addr;
            ext->trap_val = v;
            return;
        }
        if (ext->io_mode == COPROC_IO_HOOK_VM) {
            (void)io_hook_run_vm(ext, addr, v, 1u);
            return;
        }
    }
    if (m && m->log_enabled && m->log_buf &&
        !(m->log_flags & COPROC_MMIO_LOG_Z80_IO) &&
        addr >= m->log_lo && addr <= m->log_hi) {
        mmio_log_push(m, (uint16_t)addr, v);
        if (!(m->log_flags & COPROC_MMIO_LOG_PASS_THROUGH)) return;
    }
    if (b->beam && beam_mem_wr(b->beam, addr, v)) return;
    if (pager_apply_bank_rules(b->pager, (ext && ext->mem_map_enabled) ? 1 : 0, addr, v, 1)) return;
    uint8_t *p = bus_translate_ex(b, addr, 1, 0, NULL);
    if (p) {
        *p = v;
        if (ext && ext->watch_enabled && addr >= ext->watch_lo && addr < ext->watch_hi) {
            uint32_t bit = (addr - ext->watch_lo) >> ext->watch_shift;
            if (bit < 32u) ext->watch_dirty_mask |= (1u << bit);
        }
    }
}
static inline uint16_t mem_rd16(coproc_cpu_bus_t *b, uint32_t addr) {
    uint8_t lo = mem_rd(b, addr);
    uint8_t hi = mem_rd(b, addr + 1u);
    return (uint16_t)lo | (uint16_t)((uint16_t)hi << 8);
}
static inline void mem_wr16(coproc_cpu_bus_t *b, uint32_t addr, uint16_t v) {
    mem_wr(b, addr, (uint8_t)(v & 0xFFu));
    mem_wr(b, addr + 1u, (uint8_t)(v >> 8));
}
#if COPROC_ENABLE_68K
static inline uint16_t mem_rd16_be(coproc_cpu_bus_t *b, uint32_t addr) {
    uint8_t hi = mem_rd(b, addr);
    uint8_t lo = mem_rd(b, addr + 1u);
    return (uint16_t)(((uint16_t)hi << 8) | lo);
}
static inline void mem_wr16_be(coproc_cpu_bus_t *b, uint32_t addr, uint16_t v) {
    mem_wr(b, addr, (uint8_t)(v >> 8));
    mem_wr(b, addr + 1u, (uint8_t)(v & 0xFFu));
}
static inline uint32_t mem_rd32_be(coproc_cpu_bus_t *b, uint32_t addr) {
    uint16_t hi = mem_rd16_be(b, addr);
    uint16_t lo = mem_rd16_be(b, addr + 2u);
    return ((uint32_t)hi << 16) | lo;
}
static inline void mem_wr32_be(coproc_cpu_bus_t *b, uint32_t addr, uint32_t v) {
    mem_wr16_be(b, addr, (uint16_t)(v >> 16));
    mem_wr16_be(b, addr + 2u, (uint16_t)(v & 0xFFFFu));
}
#endif
static inline int bus_missed(const coproc_cpu_bus_t *b) {
    return (b->pager && b->pager->page_miss) ||
           (b->ext && b->ext->stop_reason == COPROC_CPU_STATUS_IO_READ);
}
static inline int bus_has_vectors(const coproc_cpu_bus_t *b) {
    return b && ((b->mem && b->mem_sz >= 0xFFFEu) ||
                 (b->pager && b->pager->mode != COPROC_PAGER_OFF) ||
                 (b->ext && b->ext->mem_map_enabled));
}

/* =========================================================================
 * MOS 6502 Cycle-Budgeted Core
 * ========================================================================= */
#define P65_C 0x01u
#define P65_Z 0x02u
#define P65_I 0x04u
#define P65_D 0x08u
#define P65_B 0x10u
#define P65_U 0x20u
#define P65_V 0x40u
#define P65_N 0x80u

#ifdef UN_COPROC_CPU_XTENSA_ASM
#define p65_set_zn un_asm_p65_set_zn
#else
static inline void p65_set_zn(coproc_6502_t *c, uint8_t v) {
    c->p = (uint8_t)((c->p & ~(P65_Z | P65_N)) | (v == 0 ? P65_Z : 0u) | (v & 0x80u));
}
#endif
static inline void p65_push(coproc_6502_t *c, coproc_cpu_bus_t *b, uint8_t v) {
    mem_wr(b, c->zb + 0x0100u + c->sp, v);
    c->sp--;
}
static inline uint8_t p65_pop(coproc_6502_t *c, coproc_cpu_bus_t *b) {
    c->sp++;
    return mem_rd(b, c->zb + 0x0100u + c->sp);
}
static inline void p65_push16(coproc_6502_t *c, coproc_cpu_bus_t *b, uint16_t v) {
    p65_push(c, b, (uint8_t)(v >> 8));
    p65_push(c, b, (uint8_t)(v & 0xFFu));
}
static inline uint16_t p65_pop16(coproc_6502_t *c, coproc_cpu_bus_t *b) {
    uint8_t lo = p65_pop(c, b);
    uint8_t hi = p65_pop(c, b);
    return (uint16_t)lo | (uint16_t)((uint16_t)hi << 8);
}
static inline uint8_t p65_fetch(coproc_6502_t *c, coproc_cpu_bus_t *b) {
    return mem_rd(b, c->pc++);
}
static inline uint16_t p65_fetch16(coproc_6502_t *c, coproc_cpu_bus_t *b) {
    uint8_t lo = p65_fetch(c, b);
    uint8_t hi = p65_fetch(c, b);
    return (uint16_t)lo | (uint16_t)((uint16_t)hi << 8);
}

#ifdef UN_COPROC_CPU_XTENSA_ASM
#define p65_adc    un_asm_p65_adc
#define p65_sbc    un_asm_p65_sbc
#define p65_cmp    un_asm_p65_cmp
#define p65_bit    un_asm_p65_bit
#define p65_alu_rd un_asm_p65_alu_rd
#else
static void p65_adc(coproc_6502_t *c, uint8_t m) {
    uint16_t cin = (c->p & P65_C) ? 1u : 0u;
    if (c->p & P65_D) {
        uint16_t lo = (uint16_t)((c->a & 0x0Fu) + (m & 0x0Fu) + cin);
        if (lo > 9u) lo += 6u;
        uint16_t hi = (uint16_t)((c->a >> 4) + (m >> 4) + (lo > 15u ? 1u : 0u));
        uint16_t bin = (uint16_t)c->a + m + cin;
        c->p = (uint8_t)((c->p & ~(P65_Z | P65_V | P65_N | P65_C)) |
                         ((bin & 0xFFu) == 0 ? P65_Z : 0u) |
                         ((~(c->a ^ m) & (c->a ^ bin) & 0x80u) ? P65_V : 0u));
        if (hi > 9u) hi += 6u;
        if (hi > 15u) c->p |= P65_C;
        c->a = (uint8_t)(((hi & 0x0Fu) << 4) | (lo & 0x0Fu));
        if (c->a & 0x80u) c->p |= P65_N;
    } else {
        uint16_t sum = (uint16_t)c->a + m + cin;
        c->p = (uint8_t)((c->p & ~(P65_C | P65_V)) |
                         (sum > 0xFFu ? P65_C : 0u) |
                         ((~(c->a ^ m) & (c->a ^ sum) & 0x80u) ? P65_V : 0u));
        c->a = (uint8_t)(sum & 0xFFu);
        p65_set_zn(c, c->a);
    }
}

static void p65_sbc(coproc_6502_t *c, uint8_t m) {
    uint16_t bin = (uint16_t)c->a + (uint8_t)(~m) + ((c->p & P65_C) ? 1u : 0u);
    if (c->p & P65_D) {
        int al = (int)(c->a & 0x0Fu) - (int)(m & 0x0Fu) - ((c->p & P65_C) ? 0 : 1);
        int ah = (int)(c->a >> 4) - (int)(m >> 4);
        if (al < 0) { al -= 6; ah--; }
        if (ah < 0) { ah -= 6; }
        c->p = (uint8_t)((c->p & ~(P65_C | P65_V)) |
                         (bin > 0xFFu ? P65_C : 0u) |
                         (((c->a ^ m) & (c->a ^ bin) & 0x80u) ? P65_V : 0u));
        c->a = (uint8_t)(((ah & 0x0Fu) << 4) | (al & 0x0Fu));
        p65_set_zn(c, (uint8_t)(bin & 0xFFu));
    } else {
        c->p = (uint8_t)((c->p & ~(P65_C | P65_V)) |
                         (bin > 0xFFu ? P65_C : 0u) |
                         (((c->a ^ m) & (c->a ^ bin) & 0x80u) ? P65_V : 0u));
        c->a = (uint8_t)(bin & 0xFFu);
        p65_set_zn(c, c->a);
    }
}

static void p65_cmp(coproc_6502_t *c, uint8_t reg, uint8_t m) {
    uint16_t diff = (uint16_t)reg - m;
    c->p = (uint8_t)((c->p & ~P65_C) | (reg >= m ? P65_C : 0u));
    p65_set_zn(c, (uint8_t)(diff & 0xFFu));
}

static void p65_alu_rd(coproc_6502_t *c, uint8_t op, uint8_t m) {
    switch (op) {
        case 0: c->a |= m; p65_set_zn(c, c->a); break;
        case 1: c->a &= m; p65_set_zn(c, c->a); break;
        case 2: c->a ^= m; p65_set_zn(c, c->a); break;
        case 3: p65_adc(c, m); break;
        case 5: c->a = m; p65_set_zn(c, c->a); break;
        case 6: p65_cmp(c, c->a, m); break;
        case 7: p65_sbc(c, m); break;
        default: break;
    }
}

static void p65_bit(coproc_6502_t *c, uint8_t a, uint8_t v) {
    c->p = (uint8_t)((c->p & ~(P65_Z | P65_V | P65_N)) | ((a & v) == 0 ? P65_Z : 0u) | (v & (P65_V | P65_N)));
}
#endif

void coproc_6502_reset(coproc_6502_t *c, coproc_cpu_bus_t *bus,
                       uint16_t init_pc, uint16_t init_sp) {
    memset(c, 0, sizeof(*c));
    c->sp = init_sp ? (uint8_t)(init_sp & 0xFFu) : 0xFDu;
    c->p = P65_U | P65_I;
    c->pc = (init_pc == 0xFFFFu && bus_has_vectors(bus))
          ? mem_rd16(bus, 0xFFFCu)
          : init_pc;
}

static uint32_t p65_branch(coproc_6502_t *c, coproc_cpu_bus_t *b, int cond) {
    int8_t off = (int8_t)p65_fetch(c, b);
    if (!cond) return 2u;
    uint16_t old_pc = c->pc;
    c->pc = (uint16_t)(c->pc + off);
    return ((old_pc & 0xFF00u) != (c->pc & 0xFF00u)) ? 4u : 3u;
}

/* A pointer in the zero page at zb */
static __attribute__((noinline)) uint16_t p65_ptr(coproc_cpu_bus_t *b, uint32_t zb, uint8_t zp) {
    uint8_t lo = mem_rd(b, zb + zp);
    return (uint16_t)(lo | (uint16_t)((uint16_t)mem_rd(b, zb + (uint8_t)(zp + 1u)) << 8));
}

/* The address of modes 1, 3, 5, 7: zp, abs, zp+i, abs+i. Adds to *cyc what a read takes. */
static uint32_t p65_ea(coproc_6502_t *c, coproc_cpu_bus_t *b, uint8_t op, uint8_t i, uint32_t *cyc) {
    if (!(op & 0x08u)) {
        uint8_t z = p65_fetch(c, b);
        *cyc = 3u;
        if (op & 0x10u) { z = (uint8_t)(z + i); *cyc = 4u; }
        return c->zb + z;
    }
    uint16_t base = p65_fetch16(c, b), a = base;
    *cyc = 4u;
    if (op & 0x10u) {
        a = (uint16_t)(base + i);
        if ((base ^ a) & 0xFF00u) *cyc = 5u;
    }
    return a;
}

/* Everything in modes 1, 3, 5, 7 that is not in the ORA..SBC block */
static uint32_t p65_mem_op(coproc_6502_t *c, coproc_cpu_bus_t *b, uint8_t op) {
    uint8_t kind = (uint8_t)((op & 3u) << 3 | op >> 5); /* column, row */
    uint32_t cyc;
    /* X and A+X are loaded and stored with Y as their index */
    uint32_t a = p65_ea(c, b, op, (op & 2u) && (op & 0xC0u) == 0x80u ? c->y : c->x, &cyc);
    if ((kind & 7u) == 4u) { /* stores */
        mem_wr(b, a, kind == 4u ? c->y : kind == 20u ? c->x : (uint8_t)(c->a & c->x));
        return cyc;
    }
    uint8_t v = mem_rd(b, a);
#ifdef UN_COPROC_CPU_XTENSA_ASM
    switch (kind) {
        case 5: c->y = v; p65_set_zn(c, v); return cyc;
        case 29: c->a = v; /* fall through */
        case 21: c->x = v; p65_set_zn(c, v); return cyc;
        case 6: if (!(op & 0x10u)) p65_cmp(c, c->y, v); return cyc;
        case 7: if (!(op & 0x10u)) p65_cmp(c, c->x, v); return cyc;
        case 1: if (!(op & 0x10u)) p65_bit(c, c->a, v); return cyc;
        case 16: case 17: case 18: case 19:
            v = un_asm_p65_rmw(c, (uint8_t)(kind - 16u), v); break;
        case 22: v = un_asm_p65_rmw(c, 4u, v); break;
        case 23: v = un_asm_p65_rmw(c, 5u, v); break;
        case 30: v--; mem_wr(b, a, v); p65_cmp(c, c->a, v); return (op & 0x18u) == 0x18u ? 7u : cyc + 2u;
        default: return cyc; /* the NOPs */
    }
    mem_wr(b, a, v);
#else
    uint8_t out;
    uint8_t ci = c->p & P65_C;
    switch (kind) {
        case 5: c->y = v; p65_set_zn(c, v); return cyc;
        case 29: c->a = v; /* fall through */
        case 21: c->x = v; p65_set_zn(c, v); return cyc;
        case 6: if (!(op & 0x10u)) p65_cmp(c, c->y, v); return cyc;
        case 7: if (!(op & 0x10u)) p65_cmp(c, c->x, v); return cyc;
        case 1: if (!(op & 0x10u)) p65_bit(c, c->a, v); return cyc;
        case 16: case 17: out = v >> 7; v = (uint8_t)(v << 1); if (kind == 17u) v |= ci; break;
        case 18: case 19: out = v & 1u; v >>= 1; if (kind == 19u && ci) v |= 0x80u; break;
        case 22: case 30: v--; out = ci; break;
        case 23: v++; out = ci; break;
        default: return cyc; /* the NOPs */
    }
    mem_wr(b, a, v);
    if (kind == 30u) p65_cmp(c, c->a, v);
    else {
        c->p = (uint8_t)((c->p & ~P65_C) | out);
        p65_set_zn(c, v);
    }
#endif
    return (op & 0x18u) == 0x18u ? 7u : cyc + 2u;
}

/* =========================================================================
 * HuC6280 (PC Engine): what it has beyond the 6502
 *
 * Its bank registers belong to the I/O hook program, which knows what is where:
 * TAM calls it with op 5 (addr = the mask, val = A), TMA with op 6. ST0-ST2 are
 * writes to addresses 0, 2, 3. An interrupt is ctl bit 0 for IRQ1 ($FFF8), bit 4
 * for the timer ($FFFA).
 * ========================================================================= */
static uint8_t p65_huc_io(coproc_cpu_bus_t *b, uint32_t addr, uint8_t v, uint32_t op) {
    return b->ext && b->ext->io_mode == COPROC_IO_HOOK_VM ? io_hook_run_vm(b->ext, addr, v, op) : 0u;
}

/* An instruction the 6502 has too: from its clocks to the HuC6280's */
#ifdef UN_COPROC_CPU_XTENSA_ASM
#define p65_huc_cyc un_asm_p65_huc_cyc
#else
static uint32_t p65_huc_cyc(uint8_t op, uint32_t cyc) {
    uint8_t col = op & 0x0Fu;
    if (col == 1u) return 7u;
    if (col == 0u) return (op & 0x1Fu) == 0x10u ? (cyc > 2u ? 4u : 2u) : (op & 0x80u) ? 2u : 7u;
    if (col >= 12u) return !(op & 0x10u) ? cyc + 1u : cyc == 7u ? 7u : 5u;
    if (col == 9u) return (op & 0x10u) ? 5u : 2u;
    return col >= 4u && col <= 6u && !(op & 0x10u) ? cyc + 1u : cyc;
}
#endif

/* The instructions that change nothing but registers, a bit each */
static const uint32_t k_huc_reads[8] = {
    0xA227A222u, 0xB237B232u, 0xA227B222u, 0xA227A226u,
    0x8009820Du, 0xF27FF27Fu, 0xA227B237u, 0xA227B633u,
};

/* Returns the clocks taken, or 0 for an instruction that works as on the 6502. */
static __attribute__((noinline)) uint32_t p65_huc(coproc_6502_t *c, coproc_cpu_bus_t *b, uint8_t op) {
    uint32_t zb = c->zb, a, cyc;
    uint8_t v, m = (uint8_t)(1u << ((op >> 4) & 7u)), col = op & 0x0Fu;
    if (col == 7u) { /* RMB, SMB */
        a = zb + p65_fetch(c, b);
        v = mem_rd(b, a);
        mem_wr(b, a, (op & 0x80u) ? v | m : (uint8_t)(v & ~m));
        return 7u;
    }
    if (col == 15u) { /* BBR, BBS */
        v = mem_rd(b, zb + p65_fetch(c, b));
        a = (uint32_t)(int32_t)(int8_t)p65_fetch(c, b);
        if (((v & m) != 0u) != (op >> 7)) return 6u;
        c->pc = (uint16_t)(c->pc + a);
        return 8u;
    }
    if (col == 11u) return 2u;
    if ((op & 0x1Fu) == 0x12u) { /* ORA..SBC (zp) */
        a = p65_ptr(b, zb, p65_fetch(c, b));
        if (op == 0x92u) mem_wr(b, a, c->a);
        else p65_alu_rd(c, op >> 5, mem_rd(b, a));
        return 7u;
    }
    switch (op) {
        case 0x00:
            p65_push16(c, b, (uint16_t)(c->pc + 1u));
            p65_push(c, b, (uint8_t)(c->p | P65_B | P65_U));
            c->p = (uint8_t)((c->p | P65_I) & ~P65_D);
            c->pc = mem_rd16(b, 0xFFF6u);
            return 8u;
        case 0x02: v = c->x; c->x = c->y; c->y = v; return 3u;
        case 0x22: v = c->a; c->a = c->x; c->x = v; return 3u;
        case 0x42: v = c->a; c->a = c->y; c->y = v; return 3u;
        case 0x62: c->a = 0u; return 2u;
        case 0x82: c->x = 0u; return 2u;
        case 0xC2: c->y = 0u; return 2u;
        case 0x03: case 0x13: case 0x23:
            a = op >> 4;
            (void)p65_huc_io(b, a ? a + 1u : 0u, p65_fetch(c, b), 1u);
            return 4u;
        case 0x43: v = p65_huc_io(b, p65_fetch(c, b), 0u, 6u); c->a = v; return 4u;
        case 0x53: (void)p65_huc_io(b, p65_fetch(c, b), c->a, 5u); return 5u;
        case 0x73: case 0xC3: case 0xD3: case 0xE3: case 0xF3: { /* TII TDD TIN TIA TAI */
            uint16_t src = p65_fetch16(c, b), dst = p65_fetch16(c, b), n = p65_fetch16(c, b);
            uint32_t k = 0u, len = n ? n : 0x10000u;
            int d = op == 0xC3u ? -1 : 1;
            do {
                mem_wr(b, dst, mem_rd(b, src));
                k++;
                src = (uint16_t)(op == 0xF3u ? src + ((k & 1u) ? 1 : -1) : src + d);
                if (op == 0xE3u) dst = (uint16_t)(dst + ((k & 1u) ? 1 : -1));
                else if (op != 0xD3u) dst = (uint16_t)(dst + d);
            } while (k < len);
            return 17u + 6u * len;
        }
        case 0x83: case 0x93: case 0xA3: case 0xB3: /* TST #m,zp / abs / zp,X / abs,X */
            m = p65_fetch(c, b);
            a = p65_ea(c, b, (uint8_t)(((op & 0x10u) >> 1) | ((op & 0x20u) >> 1)), c->x, &cyc);
            p65_bit(c, m, mem_rd(b, a));
            return (op & 0x10u) ? 8u : 7u;
        case 0x04: case 0x0C: case 0x14: case 0x1C: /* TSB, TRB */
            a = p65_ea(c, b, op & 0x0Fu, 0u, &cyc);
            v = mem_rd(b, a);
            mem_wr(b, a, (op & 0x10u) ? (uint8_t)(v & ~c->a) : (uint8_t)(v | c->a));
            p65_bit(c, c->a, v);
            return (op & 0x08u) ? 7u : 6u;
        case 0x34: case 0x3C: /* BIT */
            a = p65_ea(c, b, op, c->x, &cyc);
            p65_bit(c, c->a, mem_rd(b, a));
            return (op & 0x08u) ? 5u : 4u;
        case 0x89: p65_bit(c, c->a, p65_fetch(c, b)); return 2u;
        case 0x64: case 0x74: case 0x9C: case 0x9E: /* STZ */
            mem_wr(b, p65_ea(c, b, op == 0x9Cu ? 0x0Cu : op, c->x, &cyc), 0u);
            return (op & 0x08u) ? 5u : 4u;
        case 0x44: p65_push16(c, b, c->pc); cyc = 8u; goto bra; /* BSR: the address before its end */
        case 0x80: cyc = 4u;
        bra:
            a = (uint32_t)(int32_t)(int8_t)p65_fetch(c, b);
            c->pc = (uint16_t)(c->pc + a);
            return cyc;
        case 0x54: case 0xD4: return 3u; /* CSL, CSH: the clock is the caller's business */
        case 0x1A: c->a++; p65_set_zn(c, c->a); return 2u;
        case 0x3A: c->a--; p65_set_zn(c, c->a); return 2u;
        case 0x5A: p65_push(c, b, c->y); return 3u;
        case 0xDA: p65_push(c, b, c->x); return 3u;
        case 0x7A: c->y = p65_pop(c, b); p65_set_zn(c, c->y); return 4u;
        case 0xFA: c->x = p65_pop(c, b); p65_set_zn(c, c->x); return 4u;
        case 0x6C: case 0x7C:
            a = p65_fetch16(c, b);
            c->pc = mem_rd16(b, (uint16_t)(op == 0x7Cu ? a + c->x : a));
            return 7u;
        case 0xF4: /* SET: the next ORA, AND, EOR or ADC works on the zero page at X */
            v = mem_rd(b, c->pc);
            if (!(v & 0x80u) && ((v & 3u) == 1u || (v & 0x1Fu) == 0x12u)) {
                c->t = 2u; c->t_a = c->a;
                c->a = mem_rd(b, zb + c->x);
            }
            return 2u;
        case 0x33: case 0x63: case 0x5C: case 0xDC: case 0xE2: case 0xFC: return 2u; /* nothing */
        default: return 0u;
    }
}

uint32_t coproc_6502_step(coproc_6502_t *c, coproc_cpu_bus_t *b, uint32_t budget) {
    uint32_t used = 0;
    const uint32_t zb = c->zb;
    uint32_t idle_pc = 0x10000u, idle_sig = 0u;
    coproc_cpu_ext_t *ext = b ? b->ext : NULL;
    if (!b || ((!b->mem || !b->mem_sz) && !(ext && ext->mem_map_enabled)) || c->halted) return 0;
    bus_prepare_fast(b);
    const int can_snap = (b->pager && b->pager->mode != COPROC_PAGER_OFF) ||
                         (ext && ext->io_mode == COPROC_IO_HOOK_TRAP) ||
                         (b->beam && b->beam->enabled);
    coproc_6502_t snap = *c;

    while (used < budget && !c->halted && !bus_missed(b)) {
        if (ext) {
            if (ext->stop_reason) break;
            if (ext->io_mode == COPROC_IO_HOOK_VM && ext->io_next_event != 0u &&
                (int32_t)(ext->total_cycles - ext->io_next_event) >= 0) {
                (void)io_hook_run_vm(ext, 0u, 0u, 2u);
                if (ext->stop_reason) break;
            }
            if (ext->io_nmi_edge) {
                ext->io_nmi_edge = 0u;
                c->nmi_pending = 1u;
            }
        }
        uint16_t inst_pc = c->pc;
        if (can_snap) snap = *c;
        uint16_t tape_snap = 0u;
        uint32_t cyc_snap = 0u;
        if (b->beam && b->beam->enabled) {
            tape_snap = b->beam->tape_count;
            cyc_snap = b->beam->beam_cyc;
            b->beam->eol_snapped = 0u;
            for (uint8_t ti = 0; ti < b->beam->timer_count && ti < COPROC_BEAM_MAX_TIMERS; ti++) {
                coproc_beam_timer_state_t *t = &b->beam->timers[ti];
                if (t->active && (t->cfg.flags & COPROC_BTMR_FLAG_FIRE_IRQ) &&
                    b->beam->beam_cyc >= t->next_irq_cyc) {
                    (void)beam_timer_eval(t, b->beam->beam_cyc);
                    c->irq_pending = 1u;
                    if (t->cfg.flags & COPROC_BTMR_FLAG_AUTO_RELOAD)
                        beam_timer_schedule(t, b->beam->beam_cyc);
                    else
                        t->next_irq_cyc = 0xFFFFFFFFu;
                }
            }
            if ((b->beam->flags & COPROC_BEAM_FLAG_STOP_LINE) &&
                beam_cur_line(b->beam) >= b->beam->stop_at_line) {
                b->beam->sync_hit = 1u;
                break;
            }
        }
        uint32_t vec = 0u;
        if (c->nmi_pending) {
            c->nmi_pending = 0;
            vec = zb ? 0xFFFCu : 0xFFFAu;
        } else if (!(c->p & P65_I) && !c->t) {
            if (zb && ext && ext->io_firq_level) {
                vec = 0xFFFAu; /* HuC6280: the timer */
            } else if (c->irq_pending || c->irq_level || (ext && ext->io_irq_level)) {
                c->irq_pending = 0;
                vec = zb ? 0xFFF8u : 0xFFFEu;
            }
        }
        if (vec) {
            p65_push16(c, b, c->pc);
            p65_push(c, b, (uint8_t)((c->p & ~P65_B) | P65_U));
            c->p |= P65_I;
            if (zb) c->p &= (uint8_t)~P65_D;
            c->pc = mem_rd16(b, vec);
            if (can_snap && bus_missed(b)) { *c = snap; break; }
            used += 7u;
            if (ext) ext->total_cycles += 7u;
            continue;
        }
        if (ext && ext->bp_count > 0u) {
            if (ext->bp_skip_once) {
                ext->bp_skip_once = 0u;
            } else {
                uint8_t hit = 0u;
                for (uint8_t bi = 0; bi < ext->bp_count; bi++) {
                    if (ext->bp_pc[bi] == c->pc) { hit = 1u; break; }
                }
                if (hit) {
                    ext->stop_reason = COPROC_CPU_STATUS_BREAKPOINT;
                    ext->trap_addr = c->pc;
                    ext->bp_skip_once = 1u;
                    break;
                }
            }
        }

        uint8_t op = p65_fetch(c, b);
        if (can_snap && bus_missed(b)) { *c = snap; break; }
        uint32_t cyc = 2u;
        if (zb) {
            cyc = p65_huc(c, b, op);
            if (cyc) goto finish_huc;
            cyc = 2u;
        }

        switch (op) {
            case 0x10: cyc = p65_branch(c, b, !(c->p & P65_N)); goto finish_ins;
            case 0x30: cyc = p65_branch(c, b,  (c->p & P65_N)); goto finish_ins;
            case 0x50: cyc = p65_branch(c, b, !(c->p & P65_V)); goto finish_ins;
            case 0x70: cyc = p65_branch(c, b,  (c->p & P65_V)); goto finish_ins;
            case 0x90: cyc = p65_branch(c, b, !(c->p & P65_C)); goto finish_ins;
            case 0xB0: cyc = p65_branch(c, b,  (c->p & P65_C)); goto finish_ins;
            case 0xD0: cyc = p65_branch(c, b, !(c->p & P65_Z)); goto finish_ins;
            case 0xF0: cyc = p65_branch(c, b,  (c->p & P65_Z)); goto finish_ins;
            default: break;
        }

        if ((op & 0x03u) == 0x01u) {
            uint8_t aaa = (uint8_t)(op >> 5);
            uint8_t bbb = (uint8_t)((op >> 2) & 0x07u);
            uint16_t addr = 0;
            uint8_t val = 0;
            switch (bbb) {
                case 0: {
                    uint8_t zp = (uint8_t)(p65_fetch(c, b) + c->x);
                    addr = p65_ptr(b, zb, zp);
                    cyc = 6u; break;
                }
                case 1: addr = (uint16_t)(zb + p65_fetch(c, b)); cyc = 3u; break;
                case 2: val = p65_fetch(c, b); cyc = 2u; break;
                case 3: addr = p65_fetch16(c, b); cyc = 4u; break;
                case 4: {
                    uint8_t zp = p65_fetch(c, b);
                    uint16_t base = p65_ptr(b, zb, zp);
                    addr = (uint16_t)(base + c->y);
                    cyc = ((base & 0xFF00u) != (addr & 0xFF00u) || aaa == 4u) ? 6u : 5u;
                    break;
                }
                case 5: addr = (uint16_t)(zb + (uint8_t)(p65_fetch(c, b) + c->x)); cyc = 4u; break;
                case 6: {
                    uint16_t base = p65_fetch16(c, b);
                    addr = (uint16_t)(base + c->y);
                    cyc = ((base & 0xFF00u) != (addr & 0xFF00u) || aaa == 4u) ? 5u : 4u;
                    break;
                }
                case 7: {
                    uint16_t base = p65_fetch16(c, b);
                    addr = (uint16_t)(base + c->x);
                    cyc = ((base & 0xFF00u) != (addr & 0xFF00u) || aaa == 4u) ? 5u : 4u;
                    break;
                }
            }
            if (aaa == 4u) {
                if (bbb != 2u) mem_wr(b, addr, c->a);
            } else {
                if (bbb != 2u) val = mem_rd(b, addr);
                p65_alu_rd(c, aaa, val);
            }
            goto finish_ins;
        }

        switch (op) {
            case 0x00:
                c->pc++;
                p65_push16(c, b, c->pc);
                p65_push(c, b, (uint8_t)(c->p | P65_B | P65_U));
                c->p |= P65_I;
                if (bus_has_vectors(b))
                    c->pc = mem_rd16(b, 0xFFFEu);
                else c->halted = 1;
                cyc = 7u; break;
            case 0x02: case 0x12: case 0x22: case 0x32: case 0x42: case 0x52:
            case 0x62: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2:
                c->halted = 1; cyc = 2u; break;
            case 0x08: p65_push(c, b, (uint8_t)(c->p | P65_B | P65_U)); cyc = 3u; break;
            case 0x28: c->p = (uint8_t)((p65_pop(c, b) & ~P65_B) | P65_U); cyc = 4u; break;
            case 0x48: p65_push(c, b, c->a); cyc = 3u; break;
            case 0x68: c->a = p65_pop(c, b); p65_set_zn(c, c->a); cyc = 4u; break;
            case 0x18: c->p &= (uint8_t)~P65_C; break;
            case 0x38: c->p |= P65_C; break;
            case 0x58: c->p &= (uint8_t)~P65_I; break;
            case 0x78: c->p |= P65_I; break;
            case 0xB8: c->p &= (uint8_t)~P65_V; break;
            case 0xD8: c->p &= (uint8_t)~P65_D; break;
            case 0xF8: c->p |= P65_D; break;
            case 0xEA: break;
            case 0xAA: c->x = c->a; p65_set_zn(c, c->x); break;
            case 0xA8: c->y = c->a; p65_set_zn(c, c->y); break;
            case 0x8A: c->a = c->x; p65_set_zn(c, c->a); break;
            case 0x98: c->a = c->y; p65_set_zn(c, c->a); break;
            case 0xBA: c->x = c->sp; p65_set_zn(c, c->x); break;
            case 0x9A: c->sp = c->x; break;
            case 0xE8: c->x++; p65_set_zn(c, c->x); break;
            case 0xCA: c->x--; p65_set_zn(c, c->x); break;
            case 0xC8: c->y++; p65_set_zn(c, c->y); break;
            case 0x88: c->y--; p65_set_zn(c, c->y); break;
#ifdef UN_COPROC_CPU_XTENSA_ASM
            case 0x0A: case 0x2A: case 0x4A: case 0x6A:
                c->a = un_asm_p65_rmw(c, (uint8_t)(op >> 5), c->a); break;
#else
            case 0x0A: c->p = (uint8_t)((c->p & ~P65_C) | ((c->a & 0x80u) ? P65_C : 0u)); c->a <<= 1; p65_set_zn(c, c->a); break;
            case 0x4A: c->p = (uint8_t)((c->p & ~P65_C) | (c->a & 1u)); c->a >>= 1; p65_set_zn(c, c->a); break;
            case 0x2A: { uint8_t ci = (c->p & P65_C) ? 1u : 0u; c->p = (uint8_t)((c->p & ~P65_C) | ((c->a & 0x80u) ? P65_C : 0u)); c->a = (uint8_t)((c->a << 1) | ci); p65_set_zn(c, c->a); break; }
            case 0x6A: { uint8_t ci = (c->p & P65_C) ? 0x80u : 0u; c->p = (uint8_t)((c->p & ~P65_C) | (c->a & 1u)); c->a = (uint8_t)((c->a >> 1) | ci); p65_set_zn(c, c->a); break; }
#endif
            case 0x20: { uint16_t tgt = p65_fetch16(c, b); p65_push16(c, b, (uint16_t)(c->pc - 1u)); c->pc = tgt; cyc = 6u; break; }
            case 0x60: c->pc = (uint16_t)(p65_pop16(c, b) + 1u); cyc = 6u; break;
            case 0x40: c->p = (uint8_t)((p65_pop(c, b) & ~P65_B) | P65_U); c->pc = p65_pop16(c, b); cyc = 6u; break;
            case 0x4C: c->pc = p65_fetch16(c, b); cyc = 3u; break;
            case 0x6C: {
                uint16_t ptr = p65_fetch16(c, b);
                uint16_t hi_ptr = (uint16_t)((ptr & 0xFF00u) | ((ptr + 1u) & 0x00FFu));
                c->pc = (uint16_t)mem_rd(b, ptr) | (uint16_t)((uint16_t)mem_rd(b, hi_ptr) << 8);
                cyc = 5u; break;
            }
            case 0xA2: c->x = p65_fetch(c, b); p65_set_zn(c, c->x); break;
            case 0xA0: c->y = p65_fetch(c, b); p65_set_zn(c, c->y); break;
            case 0xE0: p65_cmp(c, c->x, p65_fetch(c, b)); break;
            case 0xC0: p65_cmp(c, c->y, p65_fetch(c, b)); break;
            case 0xA6: case 0xB6: case 0xAE: case 0xBE: /* LDX */
            case 0xA4: case 0xB4: case 0xAC: case 0xBC: /* LDY */
            case 0x86: case 0x96: case 0x8E: case 0x84: case 0x94: case 0x8C: /* STX, STY */
            case 0xE4: case 0xEC: case 0xC4: case 0xCC: /* CPX, CPY */
            case 0x24: case 0x2C: /* BIT */
            case 0x06: case 0x16: case 0x0E: case 0x1E: /* ASL */
            case 0x26: case 0x36: case 0x2E: case 0x3E: /* ROL */
            case 0x46: case 0x56: case 0x4E: case 0x5E: /* LSR */
            case 0x66: case 0x76: case 0x6E: case 0x7E: /* ROR */
            case 0xC6: case 0xD6: case 0xCE: case 0xDE: /* DEC */
            case 0xE6: case 0xF6: case 0xEE: case 0xFE: /* INC */
            /* Common unofficial NMOS 6502/6507 opcodes used by Atari 2600 carts */
            case 0x04: case 0x44: case 0x64: /* NOP zp */
            case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4: /* NOP zp,X */
            case 0x0C: /* NOP abs (triggers hotspots!) */
            case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC: /* NOP abs,X */
            case 0xA7: case 0xB7: case 0xAF: case 0xBF: /* LAX */
            case 0x87: case 0x97: case 0x8F: /* SAX */
            case 0xC7: case 0xD7: case 0xCF: case 0xDF: /* DCP */
                cyc = p65_mem_op(c, b, op);
                break;
            case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2:
                (void)p65_fetch(c, b); cyc = 2u; break; /* NOP #imm */
            case 0xA3: { uint8_t zp = (uint8_t)(p65_fetch(c, b) + c->x); uint16_t a = p65_ptr(b, 0u, zp); uint8_t v = mem_rd(b, a); c->a = c->x = v; p65_set_zn(c, v); cyc = 6u; break; }
            case 0xB3: { uint8_t zp = p65_fetch(c, b); uint16_t base = p65_ptr(b, 0u, zp); uint16_t a = (uint16_t)(base + c->y); uint8_t v = mem_rd(b, a); c->a = c->x = v; p65_set_zn(c, v); cyc = ((base & 0xFF00u) != (a & 0xFF00u)) ? 6u : 5u; break; }
            case 0x83: { uint8_t zp = (uint8_t)(p65_fetch(c, b) + c->x); uint16_t a = p65_ptr(b, 0u, zp); mem_wr(b, a, (uint8_t)(c->a & c->x)); cyc = 6u; break; }
            case 0xCB: { uint8_t imm = p65_fetch(c, b); uint8_t ax = (uint8_t)(c->a & c->x); c->p = (uint8_t)((c->p & ~P65_C) | (ax >= imm ? P65_C : 0u)); c->x = (uint8_t)(ax - imm); p65_set_zn(c, c->x); cyc = 2u; break; } /* SBX #imm */
            case 0x4B: { c->a &= p65_fetch(c, b); c->p = (uint8_t)((c->p & ~P65_C) | (c->a & 1u)); c->a >>= 1; p65_set_zn(c, c->a); cyc = 2u; break; } /* ALR #imm */
            case 0x0B: case 0x2B: { c->a &= p65_fetch(c, b); p65_set_zn(c, c->a); c->p = (uint8_t)((c->p & ~P65_C) | ((c->a & 0x80u) ? P65_C : 0u)); cyc = 2u; break; } /* ANC #imm */
            case 0xEB: { p65_sbc(c, p65_fetch(c, b)); cyc = 2u; break; } /* USBC #imm */
            default: cyc = 2u; break;
        }
finish_ins:
        if (zb) {
            cyc = p65_huc_cyc(op, cyc);
        finish_huc:
            if (c->t && --c->t == 0u) { /* the operation after SET worked on memory */
                mem_wr(b, zb + c->x, c->a);
                c->a = c->t_a;
                cyc += 3u;
            }
            /* A short loop that only reads, back with the same registers: it waits, for the
             * next event at the earliest. That is what music programs do most of the time. */
            if (!((k_huc_reads[op >> 5] >> (op & 31u)) & 1u)) idle_pc = 0x10000u;
            else if ((uint16_t)(inst_pc - c->pc) < 16u) {
                uint32_t sig = c->a | ((uint32_t)c->x << 8) | ((uint32_t)c->y << 16) | ((uint32_t)c->p << 24);
                if (idle_pc == inst_pc && idle_sig == sig && ext) {
                    uint32_t skip = budget - used, left = ext->io_next_event - ext->total_cycles;
                    if (ext->io_next_event && left < skip) skip = left;
                    if (cyc < skip) cyc = skip;
                }
                idle_pc = inst_pc;
                idle_sig = sig;
            }
        }
        if (can_snap && (bus_missed(b) || (b->beam && (b->beam->sync_hit || b->beam->tape_full)))) {
            *c = snap;
            if (b->beam) {
                b->beam->tape_count = tape_snap;
                b->beam->beam_cyc = cyc_snap;
                b->beam->eol_snapped = 0u;
                if (!bus_missed(b) && (b->beam->ext_flags & COPROC_BEAM_EXT_VM_FLUSH) &&
                    ext && ext->io_mode == COPROC_IO_HOOK_VM) {
                    if (b->beam->tape_full && tape_snap == 0u) break;
                    uint8_t reason = b->beam->tape_full ? 1u : 0u;
                    b->beam->sync_hit = 0u;
                    b->beam->tape_full = 0u;
                    beam_flush_to_vm(b->beam, ext, reason);
                    if (ext->stop_reason) break;
                    continue;
                }
            }
            break;
        }
        if (b->beam && b->beam->enabled) {
            if (b->beam->eol_snapped) {
                if (b->beam->beam_cyc > cyc_snap) cyc = b->beam->beam_cyc - cyc_snap;
                b->beam->eol_snapped = 0u;
            } else {
                b->beam->beam_cyc += cyc;
                if (b->beam->tape_count > tape_snap && b->beam->tape_ptr) {
                    /* 6502 stores/RMWs commit on the final cycle of the instruction */
                    uint16_t line = beam_cur_line(b->beam);
                    uint16_t dot = beam_cur_dot(b->beam);
                    uint16_t ld = (b->beam->cyc_per_line <= 128u)
                                ? (uint16_t)((line << 7) | (dot & 0x7Fu))
                                : (uint16_t)((line << 8) | (dot & 0xFFu));
                    for (uint16_t ti = tape_snap; ti < b->beam->tape_count; ti++) {
                        memcpy(b->beam->tape_ptr + (uint32_t)ti * sizeof(coproc_beam_event_t),
                               &ld, sizeof(ld));
                    }
                }
            }
        }
        used += cyc;
        if (ext) {
            ext->total_cycles += cyc;
            if (ext->stop_reason) break;
        }
    }
    if (b->beam && b->beam->enabled && (b->beam->ext_flags & COPROC_BEAM_EXT_VM_FLUSH) &&
        ext && ext->io_mode == COPROC_IO_HOOK_VM && !ext->stop_reason && !bus_missed(b)) {
        beam_flush_to_vm(b->beam, ext, 2u);
    }
    return used;
}

/* =========================================================================
 * Zilog Z80 Cycle-Budgeted Core
 * ========================================================================= */
#define Z80_C 0x01u
#define Z80_N 0x02u
#define Z80_P 0x04u
#define Z80_H 0x10u
#define Z80_Z 0x40u
#define Z80_S 0x80u

/* SM83 (Game Boy) F register layout: Z(7) N(6) H(5) C(4) 0 0 0 0 */
#define SM83_Z 0x80u
#define SM83_N 0x40u
#define SM83_H 0x20u
#define SM83_C 0x10u

static inline uint8_t z80_get_c(const coproc_z80_t *c) {
    return (c->f & (c->sm83_mode ? SM83_C : Z80_C)) ? 1u : 0u;
}
static inline uint8_t z80_pack_f(const coproc_z80_t *c, uint8_t r8, int z, int n, int h, int cy, int pv) {
    if (c->sm83_mode) {
        return (uint8_t)((z ? SM83_Z : 0u) | (n ? SM83_N : 0u) |
                         (h ? SM83_H : 0u) | (cy ? SM83_C : 0u));
    }
    return (uint8_t)((r8 & Z80_S) | (z ? Z80_Z : 0u) | (h ? Z80_H : 0u) |
                     (pv ? Z80_P : 0u) | (n ? Z80_N : 0u) | (cy ? Z80_C : 0u));
}

#ifndef UN_COPROC_CPU_XTENSA_ASM
static uint8_t z80_parity(uint8_t v) {
    v ^= v >> 4; v ^= v >> 2; v ^= v >> 1;
    return (v & 1u) ? 0u : Z80_P;
}
#endif
static inline uint16_t z80_hl(const coproc_z80_t *c) { return (uint16_t)(((uint16_t)c->h << 8) | c->l); }
static inline uint16_t z80_bc(const coproc_z80_t *c) { return (uint16_t)(((uint16_t)c->b << 8) | c->c); }
static inline uint16_t z80_de(const coproc_z80_t *c) { return (uint16_t)(((uint16_t)c->d << 8) | c->e); }
static inline uint8_t z80_fetch(coproc_z80_t *c, coproc_cpu_bus_t *b) { return mem_rd(b, c->pc++); }
static inline uint16_t z80_fetch16(coproc_z80_t *c, coproc_cpu_bus_t *b) {
    uint8_t lo = z80_fetch(c, b);
    uint8_t hi = z80_fetch(c, b);
    return (uint16_t)lo | (uint16_t)((uint16_t)hi << 8);
}
static inline void z80_push16(coproc_z80_t *c, coproc_cpu_bus_t *b, uint16_t v) {
    c->sp = (uint16_t)(c->sp - 2u);
    mem_wr16(b, c->sp, v);
}
static inline uint16_t z80_pop16(coproc_z80_t *c, coproc_cpu_bus_t *b) {
    uint16_t v = mem_rd16(b, c->sp);
    c->sp = (uint16_t)(c->sp + 2u);
    return v;
}
static uint8_t z80_rd_r(const coproc_z80_t *c, coproc_cpu_bus_t *b, uint8_t idx) {
    idx &= 7u;
    if (idx == 6u) return mem_rd(b, z80_hl(c));
#ifdef UN_COPROC_CPU_XTENSA_ASM
    return un_asm_z80_rd_reg(c, idx);
#else
    switch (idx) {
        case 0: return c->b; case 1: return c->c; case 2: return c->d; case 3: return c->e;
        case 4: return c->h; case 5: return c->l; default: return c->a;
    }
#endif
}
static void z80_wr_r(coproc_z80_t *c, coproc_cpu_bus_t *b, uint8_t idx, uint8_t v) {
    idx &= 7u;
    if (idx == 6u) { mem_wr(b, z80_hl(c), v); return; }
#ifdef UN_COPROC_CPU_XTENSA_ASM
    un_asm_z80_wr_reg(c, idx, v);
#else
    switch (idx) {
        case 0: c->b = v; break; case 1: c->c = v; break; case 2: c->d = v; break; case 3: c->e = v; break;
        case 4: c->h = v; break; case 5: c->l = v; break; default: c->a = v; break;
    }
#endif
}
#ifdef UN_COPROC_CPU_XTENSA_ASM
#define z80_rd_rp un_asm_z80_rd_rp
#define z80_wr_rp un_asm_z80_wr_rp
#define z80_cc    un_asm_z80_cc
#else
static uint16_t z80_rd_rp(const coproc_z80_t *c, uint8_t p) {
    switch (p & 3u) {
        case 0: return z80_bc(c); case 1: return z80_de(c); case 2: return z80_hl(c); default: return c->sp;
    }
}
static void z80_wr_rp(coproc_z80_t *c, uint8_t p, uint16_t v) {
    switch (p & 3u) {
        case 0: c->b = (uint8_t)(v >> 8); c->c = (uint8_t)v; break;
        case 1: c->d = (uint8_t)(v >> 8); c->e = (uint8_t)v; break;
        case 2: c->h = (uint8_t)(v >> 8); c->l = (uint8_t)v; break;
        default: c->sp = v; break;
    }
}
static uint8_t z80_cc(const coproc_z80_t *c, uint8_t y) {
    if (c->sm83_mode) {
        switch (y & 3u) {
            case 0: return !(c->f & SM83_Z);
            case 1: return  (c->f & SM83_Z);
            case 2: return !(c->f & SM83_C);
            default: return (c->f & SM83_C);
        }
    }
    switch (y & 7u) {
        case 0: return !(c->f & Z80_Z); case 1: return  (c->f & Z80_Z);
        case 2: return !(c->f & Z80_C); case 3: return  (c->f & Z80_C);
        case 4: return !(c->f & Z80_P); case 5: return  (c->f & Z80_P);
        case 6: return !(c->f & Z80_S); default: return (c->f & Z80_S);
    }
}
#endif
#ifdef UN_COPROC_CPU_XTENSA_ASM
#define z80_alu      un_asm_z80_alu
#define z80_inc8     un_asm_z80_inc8
#define z80_dec8     un_asm_z80_dec8
#define z80_cb_shift un_asm_z80_cb_shift
#else
static void z80_alu(coproc_z80_t *c, uint8_t op, uint8_t v) {
    switch (op & 7u) {
        case 0: case 1: {
            uint16_t ci = (op == 1u) ? z80_get_c(c) : 0u;
            uint16_t res = (uint16_t)c->a + v + ci;
            uint8_t r8 = (uint8_t)res;
            c->f = z80_pack_f(c, r8, r8 == 0, 0, ((c->a ^ v ^ r8) & 0x10u) != 0,
                              res > 0xFFu, (~(c->a ^ v) & (c->a ^ r8) & 0x80u) != 0);
            c->a = r8; break;
        }
        case 2: case 3: case 7: {
            uint16_t ci = (op == 3u) ? z80_get_c(c) : 0u;
            uint16_t res = (uint16_t)c->a - v - ci;
            uint8_t r8 = (uint8_t)res;
            c->f = z80_pack_f(c, r8, r8 == 0, 1, ((c->a ^ v ^ r8) & 0x10u) != 0,
                              res > 0xFFu, ((c->a ^ v) & (c->a ^ r8) & 0x80u) != 0);
            if (op != 7u) c->a = r8;
            break;
        }
        case 4: c->a &= v; c->f = z80_pack_f(c, c->a, c->a == 0, 0, 1, 0, z80_parity(c->a) != 0); break;
        case 5: c->a ^= v; c->f = z80_pack_f(c, c->a, c->a == 0, 0, 0, 0, z80_parity(c->a) != 0); break;
        case 6: c->a |= v; c->f = z80_pack_f(c, c->a, c->a == 0, 0, 0, 0, z80_parity(c->a) != 0); break;
    }
}
static uint8_t z80_inc8(coproc_z80_t *c, uint8_t v) {
    uint8_t r = (uint8_t)(v + 1u);
    c->f = z80_pack_f(c, r, r == 0, 0, (v & 0x0Fu) == 0x0Fu, z80_get_c(c) != 0, v == 0x7Fu);
    return r;
}
static uint8_t z80_dec8(coproc_z80_t *c, uint8_t v) {
    uint8_t r = (uint8_t)(v - 1u);
    c->f = z80_pack_f(c, r, r == 0, 1, (v & 0x0Fu) == 0x00u, z80_get_c(c) != 0, v == 0x80u);
    return r;
}
static uint8_t z80_cb_shift(coproc_z80_t *c, uint8_t y, uint8_t v) {
    uint8_t ci = z80_get_c(c), co = 0u;
    switch (y) {
        case 0: co = (v >> 7) & 1u; v = (uint8_t)((v << 1) | co); break;
        case 1: co = v & 1u; v = (uint8_t)((v >> 1) | (co << 7)); break;
        case 2: co = (v >> 7) & 1u; v = (uint8_t)((v << 1) | ci); break;
        case 3: co = v & 1u; v = (uint8_t)((v >> 1) | (ci << 7)); break;
        case 4: co = (v >> 7) & 1u; v = (uint8_t)(v << 1); break;
        case 5: co = v & 1u; v = (uint8_t)((v >> 1) | (v & 0x80u)); break;
        case 6:
            if (c->sm83_mode) { v = (uint8_t)((v << 4) | (v >> 4)); co = 0u; }
            else { co = (v >> 7) & 1u; v = (uint8_t)((v << 1) | 1u); }
            break;
        case 7: co = v & 1u; v = (uint8_t)(v >> 1); break;
    }
    c->f = z80_pack_f(c, v, v == 0, 0, 0, co != 0, z80_parity(v) != 0);
    return v;
}
#endif
static uint32_t z80_exec_cb(coproc_z80_t *c, coproc_cpu_bus_t *b) {
    uint8_t op = z80_fetch(c, b);
    uint8_t x = (uint8_t)(op >> 6), y = (uint8_t)((op >> 3) & 7u), z = (uint8_t)(op & 7u);
    uint8_t v = z80_rd_r(c, b, z);
    if (x == 0u) {
        z80_wr_r(c, b, z, z80_cb_shift(c, y, v));
    } else if (x == 1u) {
#ifdef UN_COPROC_CPU_XTENSA_ASM
        un_asm_z80_bit(c, y, v);
#else
        if (c->sm83_mode) {
            c->f = (uint8_t)((c->f & SM83_C) | SM83_H | (((v & (uint8_t)(1u << y)) == 0u) ? SM83_Z : 0u));
        } else {
            c->f = (uint8_t)((c->f & Z80_C) | Z80_H | (((v & (uint8_t)(1u << y)) == 0u) ? Z80_Z : 0u));
        }
#endif
    } else if (x == 2u) z80_wr_r(c, b, z, (uint8_t)(v & ~(1u << y)));
    else z80_wr_r(c, b, z, (uint8_t)(v | (1u << y)));
    return (z == 6u) ? ((x == 1u) ? 12u : 15u) : 8u;
}
static uint32_t z80_exec_idx(coproc_z80_t *c, coproc_cpu_bus_t *b, uint16_t *idx) {
    uint8_t sub = z80_fetch(c, b);
    switch (sub) {
        case 0x09: case 0x19: case 0x29: case 0x39: {
            uint16_t rp = (sub == 0x29) ? *idx : z80_rd_rp(c, (uint8_t)(sub >> 4));
#ifdef UN_COPROC_CPU_XTENSA_ASM
            *idx = un_asm_z80_add16(c, *idx, rp, 1u);
#else
            uint32_t sum = (uint32_t)*idx + rp;
            c->f = (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) |
                             (((((*idx) & 0x0FFFu) + (rp & 0x0FFFu)) > 0x0FFFu) ? Z80_H : 0u) |
                             (sum > 0xFFFFu ? Z80_C : 0u));
            *idx = (uint16_t)sum;
#endif
            return 15u;
        }
        case 0x21: *idx = z80_fetch16(c, b); return 14u;
        case 0x22: mem_wr16(b, z80_fetch16(c, b), *idx); return 20u;
        case 0x23: (*idx)++; return 10u;
        case 0x2A: *idx = mem_rd16(b, z80_fetch16(c, b)); return 20u;
        case 0x2B: (*idx)--; return 10u;
        case 0x34: { uint16_t ea = (uint16_t)(*idx + (int8_t)z80_fetch(c, b)); mem_wr(b, ea, z80_inc8(c, mem_rd(b, ea))); return 23u; }
        case 0x35: { uint16_t ea = (uint16_t)(*idx + (int8_t)z80_fetch(c, b)); mem_wr(b, ea, z80_dec8(c, mem_rd(b, ea))); return 23u; }
        case 0x36: { uint16_t ea = (uint16_t)(*idx + (int8_t)z80_fetch(c, b)); mem_wr(b, ea, z80_fetch(c, b)); return 19u; }
        case 0x46: case 0x4E: case 0x56: case 0x5E: case 0x66: case 0x6E: case 0x7E: {
            uint16_t ea = (uint16_t)(*idx + (int8_t)z80_fetch(c, b));
            z80_wr_r(c, b, (uint8_t)((sub >> 3) & 7u), mem_rd(b, ea));
            return 19u;
        }
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x77: {
            uint16_t ea = (uint16_t)(*idx + (int8_t)z80_fetch(c, b));
            mem_wr(b, ea, z80_rd_r(c, b, (uint8_t)(sub & 7u)));
            return 19u;
        }
        case 0x86: case 0x8E: case 0x96: case 0x9E: case 0xA6: case 0xAE: case 0xB6: case 0xBE: {
            uint16_t ea = (uint16_t)(*idx + (int8_t)z80_fetch(c, b));
            z80_alu(c, (uint8_t)((sub >> 3) & 7u), mem_rd(b, ea));
            return 19u;
        }
        case 0xCB: {
            uint16_t ea = (uint16_t)(*idx + (int8_t)z80_fetch(c, b));
            uint8_t cop = z80_fetch(c, b);
            uint8_t x = (uint8_t)(cop >> 6), y = (uint8_t)((cop >> 3) & 7u), z = (uint8_t)(cop & 7u);
            uint8_t v = mem_rd(b, ea);
            if (x == 0u) { v = z80_cb_shift(c, y, v); mem_wr(b, ea, v); }
            else if (x == 1u) {
#ifdef UN_COPROC_CPU_XTENSA_ASM
                un_asm_z80_bit(c, y, v);
#else
                c->f = (uint8_t)((c->f & Z80_C) | Z80_H | (((v & (uint8_t)(1u << y)) == 0u) ? Z80_Z : 0u));
#endif
                return 20u;
            } else if (x == 2u) { v = (uint8_t)(v & ~(1u << y)); mem_wr(b, ea, v); }
            else { v = (uint8_t)(v | (1u << y)); mem_wr(b, ea, v); }
            if (z != 6u) z80_wr_r(c, b, z, v);
            return 23u;
        }
        case 0xE1: *idx = z80_pop16(c, b); return 14u;
        case 0xE3: { uint16_t t = mem_rd16(b, c->sp); mem_wr16(b, c->sp, *idx); *idx = t; return 23u; }
        case 0xE5: z80_push16(c, b, *idx); return 15u;
        case 0xE9: c->pc = *idx; return 8u;
        case 0xF9: c->sp = *idx; return 10u;
        default: return 8u;
    }
}
static void z80_io_out(coproc_cpu_bus_t *b, uint16_t port, uint8_t v) {
    uint8_t port8 = (uint8_t)(port & 0xFFu);
    coproc_mmio_t *m = b->mmio;
    if (m && m->apu_write && (m->apu_mmio_flags & COPROC_APU_MMIO_Z80_IO)) {
        uint16_t ap = (m->apu_mmio_hi <= 0xFFu) ? (uint16_t)port8 : port;
        if (ap >= m->apu_mmio_lo && ap <= m->apu_mmio_hi) {
            m->apu_write(m->apu_ctx, port, v);
            if (m->apu_mmio_flags & COPROC_APU_MMIO_SWALLOW) return;
        }
    }
    coproc_cpu_ext_t *ext = b->ext;
    if (ext && ext->io_mode != COPROC_IO_HOOK_OFF &&
        (ext->io_flags & COPROC_IO_HOOK_FLAG_Z80_IO)) {
        uint16_t pchk = (ext->io_hi <= 0xFFu) ? (uint16_t)port8 : port;
        if (pchk >= ext->io_lo && pchk <= ext->io_hi) {
            if (ext->io_mode == COPROC_IO_HOOK_TRAP) {
                ext->stop_reason = COPROC_CPU_STATUS_IO_WRITE;
                ext->trap_addr = port;
                ext->trap_val = v;
                return;
            }
            if (ext->io_mode == COPROC_IO_HOOK_VM) {
                (void)io_hook_run_vm(ext, port, v, 1u);
                return;
            }
        }
    }
    if (m && m->log_enabled && m->log_buf &&
        (m->log_flags & COPROC_MMIO_LOG_Z80_IO)) {
        uint16_t lp = (m->log_hi <= 0xFFu) ? (uint16_t)port8 : port;
        if (lp >= m->log_lo && lp <= m->log_hi) {
            mmio_log_push(m, lp, v);
        }
    }
}
static uint8_t z80_io_in(coproc_cpu_bus_t *b, uint16_t port) {
    uint8_t port8 = (uint8_t)(port & 0xFFu);
    coproc_cpu_ext_t *ext = b->ext;
    if (ext && ext->io_mode != COPROC_IO_HOOK_OFF &&
        (ext->io_flags & COPROC_IO_HOOK_FLAG_Z80_IO)) {
        uint16_t pchk = (ext->io_hi <= 0xFFu) ? (uint16_t)port8 : port;
        if (pchk >= ext->io_lo && pchk <= ext->io_hi) {
            if (ext->io_mode == COPROC_IO_HOOK_TRAP) {
                if (ext->trap_reply_ready && ext->trap_reply_addr == port) {
                    ext->trap_reply_ready = 0u;
                    return ext->trap_reply_val;
                }
                ext->stop_reason = COPROC_CPU_STATUS_IO_READ;
                ext->trap_addr = port;
                return 0u;
            }
            if (ext->io_mode == COPROC_IO_HOOK_VM) {
                return io_hook_run_vm(ext, port, 0u, 0u);
            }
        }
    }
    coproc_mmio_t *m = b->mmio;
    if (m && m->log_enabled && m->log_buf &&
        (m->log_flags & (COPROC_MMIO_LOG_Z80_IO | COPROC_MMIO_LOG_TRAP_READS)) ==
            (COPROC_MMIO_LOG_Z80_IO | COPROC_MMIO_LOG_TRAP_READS)) {
        uint16_t lp = (m->log_hi <= 0xFFu) ? (uint16_t)port8 : port;
        if (lp >= m->log_lo && lp <= m->log_hi) {
            mmio_log_push(m, lp, 0u);
        }
    }
    return 0xFFu;
}
#ifdef UN_COPROC_CPU_XTENSA_ASM
#define z80_set_szp un_asm_z80_set_szp
#else
static inline void z80_set_szp(coproc_z80_t *c, uint8_t v) {
    c->f = (uint8_t)((c->f & Z80_C) | (v & Z80_S) | (v == 0u ? Z80_Z : 0u) | z80_parity(v));
}
#endif
static uint32_t z80_exec_ed(coproc_z80_t *c, coproc_cpu_bus_t *b) {
    uint8_t op = z80_fetch(c, b);
    switch (op) {
        case 0x44: { uint8_t a = c->a; c->a = 0; z80_alu(c, 2, a); return 8u; }
        case 0x45: case 0x4D: c->iff1 = c->iff2; c->pc = z80_pop16(c, b); return 14u;
        case 0x46: c->im = 0; return 8u; case 0x56: c->im = 1; return 8u; case 0x5E: c->im = 2; return 8u;
        case 0x47: c->i = c->a; return 9u; case 0x4F: c->r = c->a; return 9u;
        case 0x57: c->a = c->i; return 9u; case 0x5F: c->a = c->r; return 9u;
        case 0x43: case 0x53: case 0x63: case 0x73:
            mem_wr16(b, z80_fetch16(c, b), z80_rd_rp(c, (uint8_t)((op >> 4) & 3u))); return 20u;
        case 0x41: case 0x49: case 0x51: case 0x59: case 0x61: case 0x69: case 0x79: {
            /* OUT (C), r */
            z80_io_out(b, z80_bc(c), z80_rd_r(c, b, (uint8_t)((op >> 3) & 7u)));
            return 12u;
        }
        case 0x40: case 0x48: case 0x50: case 0x58: case 0x60: case 0x68: case 0x78: {
            /* IN r, (C) */
            uint8_t v = z80_io_in(b, z80_bc(c));
            z80_wr_r(c, b, (uint8_t)((op >> 3) & 7u), v);
            z80_set_szp(c, v);
            return 12u;
        }
        case 0x42: case 0x52: case 0x62: case 0x72: {
            /* SBC HL, rr */
            uint16_t hl = z80_hl(c), rp = z80_rd_rp(c, (uint8_t)((op >> 4) & 3u));
#ifdef UN_COPROC_CPU_XTENSA_ASM
            uint16_t r16 = un_asm_z80_add16(c, hl, rp, 3u);
#else
            uint32_t ci = z80_get_c(c);
            uint32_t diff = (uint32_t)hl - rp - ci;
            uint16_t r16 = (uint16_t)diff;
            uint8_t ov = (((hl ^ rp) & (hl ^ r16)) & 0x8000u) != 0u;
            uint8_t hc = (((hl & 0x0FFFu) < (rp & 0x0FFFu) + ci)) ? 1u : 0u;
            c->f = (uint8_t)(((r16 >> 8) & Z80_S) | (r16 == 0u ? Z80_Z : 0u) |
                             (hc ? Z80_H : 0u) | (ov ? Z80_P : 0u) | Z80_N |
                             (diff > 0xFFFFu ? Z80_C : 0u));
#endif
            c->h = (uint8_t)(r16 >> 8); c->l = (uint8_t)r16; return 15u;
        }
        case 0x4A: case 0x5A: case 0x6A: case 0x7A: {
            /* ADC HL, rr */
            uint16_t hl = z80_hl(c), rp = z80_rd_rp(c, (uint8_t)((op >> 4) & 3u));
#ifdef UN_COPROC_CPU_XTENSA_ASM
            uint16_t r16 = un_asm_z80_add16(c, hl, rp, 2u);
#else
            uint32_t ci = z80_get_c(c);
            uint32_t sum = (uint32_t)hl + rp + ci;
            uint16_t r16 = (uint16_t)sum;
            uint8_t ov = ((~(hl ^ rp) & (hl ^ r16)) & 0x8000u) != 0u;
            uint8_t hc = (((hl & 0x0FFFu) + (rp & 0x0FFFu) + ci) > 0x0FFFu) ? 1u : 0u;
            c->f = (uint8_t)(((r16 >> 8) & Z80_S) | (r16 == 0u ? Z80_Z : 0u) |
                             (hc ? Z80_H : 0u) | (ov ? Z80_P : 0u) |
                             (sum > 0xFFFFu ? Z80_C : 0u));
#endif
            c->h = (uint8_t)(r16 >> 8); c->l = (uint8_t)r16; return 15u;
        }
        case 0x67: case 0x6F: { /* RRD / RLD */
            uint16_t hl = z80_hl(c);
            uint8_t m = mem_rd(b, hl);
#ifdef UN_COPROC_CPU_XTENSA_ASM
            mem_wr(b, hl, un_asm_z80_ed_rot(c, m, (op == 0x6Fu) ? 1u : 0u));
#else
            uint8_t a_lo = (uint8_t)(c->a & 0x0Fu);
            if (op == 0x67u) {
                c->a = (uint8_t)((c->a & 0xF0u) | (m & 0x0Fu));
                mem_wr(b, hl, (uint8_t)((a_lo << 4) | (m >> 4)));
            } else {
                c->a = (uint8_t)((c->a & 0xF0u) | (m >> 4));
                mem_wr(b, hl, (uint8_t)((m << 4) | a_lo));
            }
            z80_set_szp(c, c->a);
#endif
            return 18u;
        }
        case 0x4B: case 0x5B: case 0x6B: case 0x7B:
            z80_wr_rp(c, (uint8_t)((op >> 4) & 3u), mem_rd16(b, z80_fetch16(c, b))); return 20u;
        case 0xA0: case 0xB0: case 0xA8: case 0xB8: {
            int step = (op & 0x08u) ? -1 : 1;
            uint16_t hl = z80_hl(c), de = z80_de(c), bc = z80_bc(c);
            mem_wr(b, de, mem_rd(b, hl));
            hl = (uint16_t)(hl + step); de = (uint16_t)(de + step); bc--;
            c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl;
            c->d = (uint8_t)(de >> 8); c->e = (uint8_t)de;
            c->b = (uint8_t)(bc >> 8); c->c = (uint8_t)bc;
            c->f = (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_C)) | (bc ? Z80_P : 0u));
            if ((op & 0x10u) && bc) { c->pc = (uint16_t)(c->pc - 2u); return 21u; }
            return 16u;
        }
        case 0xA1: case 0xB1: case 0xA9: case 0xB9: {
            int step = (op & 0x08u) ? -1 : 1;
            uint16_t hl = z80_hl(c), bc = z80_bc(c);
            uint8_t m = mem_rd(b, hl);
            hl = (uint16_t)(hl + step); bc--;
            c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl;
            c->b = (uint8_t)(bc >> 8); c->c = (uint8_t)bc;
#ifdef UN_COPROC_CPU_XTENSA_ASM
            uint8_t r = un_asm_z80_cpi_flags(c, m, bc);
#else
            uint8_t r = (uint8_t)(c->a - m);
            c->f = (uint8_t)((c->f & Z80_C) | (r & Z80_S) | (r == 0u ? Z80_Z : 0u) |
                             (((c->a & 0x0Fu) < (m & 0x0Fu)) ? Z80_H : 0u) |
                             (bc ? Z80_P : 0u) | Z80_N);
#endif
            if ((op & 0x10u) && bc && r != 0u) { c->pc = (uint16_t)(c->pc - 2u); return 21u; }
            return 16u;
        }
        case 0xA2: case 0xB2: case 0xAA: case 0xBA: {
            int step = (op & 0x08u) ? -1 : 1;
            uint16_t hl = z80_hl(c);
            mem_wr(b, hl, z80_io_in(b, z80_bc(c)));
            hl = (uint16_t)(hl + step); c->b--;
            c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl;
            c->f = (uint8_t)((c->f & Z80_C) | (c->b == 0u ? Z80_Z : 0u) | Z80_N);
            if ((op & 0x10u) && c->b) { c->pc = (uint16_t)(c->pc - 2u); return 21u; }
            return 16u;
        }
        case 0xA3: case 0xB3: case 0xAB: case 0xBB: {
            int step = (op & 0x08u) ? -1 : 1;
            uint16_t hl = z80_hl(c);
            uint8_t v = mem_rd(b, hl);
            c->b--; /* OUTI/OUTD/OTIR/OTDR put the decremented B on A15..A8 (CPC CRTC/GA rely on this) */
            z80_io_out(b, z80_bc(c), v);
            hl = (uint16_t)(hl + step);
            c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl;
            c->f = (uint8_t)((c->f & Z80_C) | (c->b == 0u ? Z80_Z : 0u) | Z80_N);
            if ((op & 0x10u) && c->b) { c->pc = (uint16_t)(c->pc - 2u); return 21u; }
            return 16u;
        }
        default: return 8u;
    }
}

void coproc_z80_reset(coproc_z80_t *c, uint16_t init_pc, uint16_t init_sp) {
    memset(c, 0, sizeof(*c));
    c->pc = (init_pc == 0xFFFFu) ? 0u : init_pc;
    c->sp = init_sp ? init_sp : 0xFFFFu;
}

uint32_t coproc_z80_step(coproc_z80_t *c, coproc_cpu_bus_t *b, uint32_t budget) {
    uint32_t used = 0;
    coproc_cpu_ext_t *ext = b ? b->ext : NULL;
    if (!b || ((!b->mem || !b->mem_sz) && !(ext && ext->mem_map_enabled))) return 0;
    bus_prepare_fast(b);
    const int can_snap = (b->pager && b->pager->mode != COPROC_PAGER_OFF) ||
                         (ext && ext->io_mode == COPROC_IO_HOOK_TRAP);
    coproc_z80_t snap = *c;

    while (used < budget && !bus_missed(b)) {
        if (ext) {
            if (ext->stop_reason) break;
            if (ext->io_mode == COPROC_IO_HOOK_VM && ext->io_next_event != 0u &&
                (int32_t)(ext->total_cycles - ext->io_next_event) >= 0) {
                (void)io_hook_run_vm(ext, 0u, 0u, 2u);
                if (ext->stop_reason) break;
            }
            if (ext->io_nmi_edge) {
                ext->io_nmi_edge = 0u;
                c->nmi_pending = 1u;
            }
            if (ext->io_mode == COPROC_IO_HOOK_VM) {
                c->irq_pending = ext->io_irq_level ? 1u : 0u;
            } else if (ext->io_irq_level) {
                c->irq_pending = 1u;
            }
        }
        if (can_snap) snap = *c;
        if (c->nmi_pending) {
            c->nmi_pending = 0; c->halted = 0; c->iff2 = c->iff1; c->iff1 = 0;
            z80_push16(c, b, c->pc); c->pc = 0x0066u;
            if (can_snap && bus_missed(b)) { *c = snap; break; }
            used += 11u;
            if (ext) ext->total_cycles += 11u;
            continue;
        }
        if (c->irq_pending && c->iff1) {
            c->irq_pending = 0; c->halted = 0; c->iff1 = c->iff2 = 0;
            z80_push16(c, b, c->pc);
            if (c->sm83_mode) c->pc = c->irq_vec;
            else c->pc = (c->im == 2u) ? mem_rd16(b, (uint32_t)(((uint16_t)c->i << 8) | c->irq_vec))
                       : (c->im == 1u ? 0x0038u : (uint16_t)(c->irq_vec & 0x38u));
            if (can_snap && bus_missed(b)) { *c = snap; break; }
            used += 13u;
            if (ext) ext->total_cycles += 13u;
            continue;
        }
        if (c->halted) {
            if (ext && ext->io_mode == COPROC_IO_HOOK_VM && ext->io_next_event != 0u) {
                int32_t rem_ev = (int32_t)(ext->io_next_event - ext->total_cycles);
                uint32_t rem_bud = budget - used;
                uint32_t adv = (rem_ev > 0 && (uint32_t)rem_ev < rem_bud) ? (uint32_t)rem_ev : rem_bud;
                if (adv < 4u) adv = 4u;
                used += adv;
                ext->total_cycles += adv;
                continue;
            }
            break;
        }

        uint8_t op = z80_fetch(c, b);
        if (can_snap && bus_missed(b)) { *c = snap; break; }
        c->r = (uint8_t)((c->r & 0x80u) | ((c->r + 1u) & 0x7Fu));
        uint32_t cyc = 4u;

        if (op == 0x76) { c->halted = 1; used += 4u; if (ext) ext->total_cycles += 4u; continue; }
        if (op >= 0x40 && op <= 0x7F) {
            uint8_t dst = (uint8_t)((op >> 3) & 7u), src = (uint8_t)(op & 7u);
            z80_wr_r(c, b, dst, z80_rd_r(c, b, src));
            cyc = (dst == 6u || src == 6u) ? 7u : 4u;
            goto z80_done;
        }
        if (op >= 0x80 && op <= 0xBF) {
            uint8_t src = (uint8_t)(op & 7u);
            z80_alu(c, (uint8_t)((op >> 3) & 7u), z80_rd_r(c, b, src));
            cyc = (src == 6u) ? 7u : 4u;
            goto z80_done;
        }
        switch (op) {
            case 0x00: break;
            case 0x01: case 0x11: case 0x21: case 0x31: z80_wr_rp(c, (uint8_t)(op >> 4), z80_fetch16(c, b)); cyc = 10u; break;
            case 0x03: case 0x13: case 0x23: case 0x33: z80_wr_rp(c, (uint8_t)(op >> 4), (uint16_t)(z80_rd_rp(c, (uint8_t)(op >> 4)) + 1u)); cyc = 6u; break;
            case 0x0B: case 0x1B: case 0x2B: case 0x3B: z80_wr_rp(c, (uint8_t)(op >> 4), (uint16_t)(z80_rd_rp(c, (uint8_t)(op >> 4)) - 1u)); cyc = 6u; break;
            case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C: {
                uint8_t r = (uint8_t)((op >> 3) & 7u); z80_wr_r(c, b, r, z80_inc8(c, z80_rd_r(c, b, r))); cyc = (r == 6u) ? 11u : 4u; break;
            }
            case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D: {
                uint8_t r = (uint8_t)((op >> 3) & 7u); z80_wr_r(c, b, r, z80_dec8(c, z80_rd_r(c, b, r))); cyc = (r == 6u) ? 11u : 4u; break;
            }
            case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E: {
                uint8_t r = (uint8_t)((op >> 3) & 7u); z80_wr_r(c, b, r, z80_fetch(c, b)); cyc = (r == 6u) ? 10u : 7u; break;
            }
            case 0x02: mem_wr(b, z80_bc(c), c->a); cyc = 7u; break;
            case 0x0A: c->a = mem_rd(b, z80_bc(c)); cyc = 7u; break;
            case 0x12: mem_wr(b, z80_de(c), c->a); cyc = 7u; break;
            case 0x1A: c->a = mem_rd(b, z80_de(c)); cyc = 7u; break;
            case 0x22:
                if (c->sm83_mode) { uint16_t hl = z80_hl(c); mem_wr(b, hl++, c->a); c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl; cyc = 8u; }
                else { mem_wr16(b, z80_fetch16(c, b), z80_hl(c)); cyc = 16u; }
                break;
            case 0x2A:
                if (c->sm83_mode) { uint16_t hl = z80_hl(c); c->a = mem_rd(b, hl++); c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl; cyc = 8u; }
                else { uint16_t v = mem_rd16(b, z80_fetch16(c, b)); c->h = (uint8_t)(v >> 8); c->l = (uint8_t)v; cyc = 16u; }
                break;
            case 0x32:
                if (c->sm83_mode) { uint16_t hl = z80_hl(c); mem_wr(b, hl--, c->a); c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl; cyc = 8u; }
                else { mem_wr(b, z80_fetch16(c, b), c->a); cyc = 13u; }
                break;
            case 0x3A:
                if (c->sm83_mode) { uint16_t hl = z80_hl(c); c->a = mem_rd(b, hl--); c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl; cyc = 8u; }
                else { c->a = mem_rd(b, z80_fetch16(c, b)); cyc = 13u; }
                break;
            case 0x09: case 0x19: case 0x29: case 0x39: {
                uint16_t hl = z80_hl(c), rp = z80_rd_rp(c, (uint8_t)(op >> 4));
#ifdef UN_COPROC_CPU_XTENSA_ASM
                uint16_t sum = un_asm_z80_add16(c, hl, rp, 0u);
                cyc = c->sm83_mode ? 8u : 11u;
#else
                uint32_t sum = (uint32_t)hl + rp;
                if (c->sm83_mode) {
                    c->f = (uint8_t)((c->f & SM83_Z) |
                                     ((((hl & 0x0FFFu) + (rp & 0x0FFFu)) > 0x0FFFu) ? SM83_H : 0u) |
                                     (sum > 0xFFFFu ? SM83_C : 0u));
                    cyc = 8u;
                } else {
                    c->f = (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | (sum > 0xFFFFu ? Z80_C : 0u));
                    cyc = 11u;
                }
#endif
                c->h = (uint8_t)(sum >> 8); c->l = (uint8_t)sum; break;
            }
            case 0x08:
                if (c->sm83_mode) { mem_wr16(b, z80_fetch16(c, b), c->sp); cyc = 20u; }
                else { uint8_t t; t = c->a; c->a = c->a2; c->a2 = t; t = c->f; c->f = c->f2; c->f2 = t; }
                break;
            case 0xD9:
                if (c->sm83_mode) { c->iff1 = c->iff2 = 1; c->pc = z80_pop16(c, b); cyc = 16u; }
                else { uint8_t t; t=c->b;c->b=c->b2;c->b2=t; t=c->c;c->c=c->c2;c->c2=t; t=c->d;c->d=c->d2;c->d2=t; t=c->e;c->e=c->e2;c->e2=t; t=c->h;c->h=c->h2;c->h2=t; t=c->l;c->l=c->l2;c->l2=t; }
                break;
            case 0xEB: { uint8_t t; t=c->d;c->d=c->h;c->h=t; t=c->e;c->e=c->l;c->l=t; break; }
            case 0x10:
                if (c->sm83_mode) { (void)z80_fetch(c, b); c->halted = 1; used += 4u; goto z80_done; }
                else { int8_t d = (int8_t)z80_fetch(c, b); c->b--; if (c->b) { c->pc = (uint16_t)(c->pc + d); cyc = 13u; } else cyc = 8u; }
                break;
            case 0x18: { int8_t d = (int8_t)z80_fetch(c, b); c->pc = (uint16_t)(c->pc + d); cyc = 12u; break; }
            case 0x20: case 0x28: case 0x30: case 0x38: {
                int8_t d = (int8_t)z80_fetch(c, b);
                if (z80_cc(c, (uint8_t)((op - 0x20u) >> 3))) { c->pc = (uint16_t)(c->pc + d); cyc = 12u; } else cyc = 7u;
                break;
            }
            case 0xC3: c->pc = z80_fetch16(c, b); cyc = 10u; break;
            case 0xE9: c->pc = z80_hl(c); cyc = 4u; break;
            case 0xC2: case 0xCA: case 0xD2: case 0xDA:
                { uint16_t tgt = z80_fetch16(c, b); if (z80_cc(c, (uint8_t)((op >> 3) & 7u))) c->pc = tgt; cyc = 10u; break; }
            case 0xE2:
                if (c->sm83_mode) { mem_wr(b, 0xFF00u | c->c, c->a); cyc = 8u; }
                else { uint16_t tgt = z80_fetch16(c, b); if (z80_cc(c, 4u)) c->pc = tgt; cyc = 10u; }
                break;
            case 0xF2:
                if (c->sm83_mode) { c->a = mem_rd(b, 0xFF00u | c->c); cyc = 8u; }
                else { uint16_t tgt = z80_fetch16(c, b); if (z80_cc(c, 6u)) c->pc = tgt; cyc = 10u; }
                break;
            case 0xEA:
                if (c->sm83_mode) { mem_wr(b, z80_fetch16(c, b), c->a); cyc = 16u; }
                else { uint16_t tgt = z80_fetch16(c, b); if (z80_cc(c, 5u)) c->pc = tgt; cyc = 10u; }
                break;
            case 0xFA:
                if (c->sm83_mode) { c->a = mem_rd(b, z80_fetch16(c, b)); cyc = 16u; }
                else { uint16_t tgt = z80_fetch16(c, b); if (z80_cc(c, 7u)) c->pc = tgt; cyc = 10u; }
                break;
            case 0xCD: { uint16_t tgt = z80_fetch16(c, b); z80_push16(c, b, c->pc); c->pc = tgt; cyc = 17u; break; }
            case 0xC4: case 0xCC: case 0xD4: case 0xDC: case 0xE4: case 0xEC: case 0xF4: case 0xFC: {
                uint16_t tgt = z80_fetch16(c, b); if (z80_cc(c, (uint8_t)((op >> 3) & 7u))) { z80_push16(c, b, c->pc); c->pc = tgt; cyc = 17u; } else cyc = 10u; break;
            }
            case 0xC9: c->pc = z80_pop16(c, b); cyc = 10u; break;
            case 0xC0: case 0xC8: case 0xD0: case 0xD8:
                if (z80_cc(c, (uint8_t)((op >> 3) & 7u))) { c->pc = z80_pop16(c, b); cyc = 11u; } else cyc = 5u; break;
            case 0xE0:
                if (c->sm83_mode) { mem_wr(b, 0xFF00u | z80_fetch(c, b), c->a); cyc = 12u; }
                else if (z80_cc(c, 4u)) { c->pc = z80_pop16(c, b); cyc = 11u; } else cyc = 5u;
                break;
            case 0xF0:
                if (c->sm83_mode) { c->a = mem_rd(b, 0xFF00u | z80_fetch(c, b)); cyc = 12u; }
                else if (z80_cc(c, 6u)) { c->pc = z80_pop16(c, b); cyc = 11u; } else cyc = 5u;
                break;
            case 0xE8:
                if (c->sm83_mode) {
                    int8_t d = (int8_t)z80_fetch(c, b);
#ifdef UN_COPROC_CPU_XTENSA_ASM
                    c->sp = un_asm_z80_add_sp(c, d); cyc = 16u;
#else
                    uint8_t u = (uint8_t)d;
                    c->f = (uint8_t)((((c->sp & 0x0Fu) + (u & 0x0Fu)) > 0x0Fu ? SM83_H : 0u) |
                                     (((c->sp & 0xFFu) + u) > 0xFFu ? SM83_C : 0u));
                    c->sp = (uint16_t)(c->sp + d); cyc = 16u;
#endif
                } else if (z80_cc(c, 5u)) { c->pc = z80_pop16(c, b); cyc = 11u; } else cyc = 5u;
                break;
            case 0xF8:
                if (c->sm83_mode) {
                    int8_t d = (int8_t)z80_fetch(c, b);
#ifdef UN_COPROC_CPU_XTENSA_ASM
                    uint16_t res = un_asm_z80_add_sp(c, d);
#else
                    uint8_t u = (uint8_t)d;
                    c->f = (uint8_t)((((c->sp & 0x0Fu) + (u & 0x0Fu)) > 0x0Fu ? SM83_H : 0u) |
                                     (((c->sp & 0xFFu) + u) > 0xFFu ? SM83_C : 0u));
                    uint16_t res = (uint16_t)(c->sp + d);
#endif
                    c->h = (uint8_t)(res >> 8); c->l = (uint8_t)res; cyc = 12u;
                } else if (z80_cc(c, 7u)) { c->pc = z80_pop16(c, b); cyc = 11u; } else cyc = 5u;
                break;
            case 0xC5: z80_push16(c, b, z80_bc(c)); cyc = 11u; break; case 0xD5: z80_push16(c, b, z80_de(c)); cyc = 11u; break;
            case 0xE5: z80_push16(c, b, z80_hl(c)); cyc = 11u; break; case 0xF5: z80_push16(c, b, (uint16_t)(((uint16_t)c->a << 8) | c->f)); cyc = 11u; break;
            case 0xC1: z80_wr_rp(c, 0, z80_pop16(c, b)); cyc = 10u; break; case 0xD1: z80_wr_rp(c, 1, z80_pop16(c, b)); cyc = 10u; break;
            case 0xE1: z80_wr_rp(c, 2, z80_pop16(c, b)); cyc = 10u; break;
            case 0xF1: { uint16_t af = z80_pop16(c, b); c->a = (uint8_t)(af >> 8); c->f = (uint8_t)(c->sm83_mode ? (af & 0xF0u) : af); cyc = 10u; break; }
            case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE:
                z80_alu(c, (uint8_t)((op >> 3) & 7u), z80_fetch(c, b)); cyc = 7u; break;
            case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF:
                z80_push16(c, b, c->pc); c->pc = (uint16_t)(op & 0x38u); cyc = 11u; break;
            case 0xF3: c->iff1 = c->iff2 = 0; break; case 0xFB: c->iff1 = c->iff2 = 1; break;
            case 0x27: { /* DAA (SM83 and Z80 exact flag rules) */
#ifdef UN_COPROC_CPU_XTENSA_ASM
                un_asm_z80_daa(c);
#else
                uint8_t a = c->a;
                if (c->sm83_mode) {
                    uint8_t cy = (c->f & SM83_C) ? 1u : 0u;
                    if (!(c->f & SM83_N)) {
                        if (cy || a > 0x99u) { a = (uint8_t)(a + 0x60u); cy = 1u; }
                        if ((c->f & SM83_H) || (a & 0x0Fu) > 0x09u) a = (uint8_t)(a + 0x06u);
                    } else {
                        if (cy) a = (uint8_t)(a - 0x60u);
                        if (c->f & SM83_H) a = (uint8_t)(a - 0x06u);
                    }
                    c->f = (uint8_t)((c->f & SM83_N) | (a == 0u ? SM83_Z : 0u) | (cy ? SM83_C : 0u));
                } else {
                    uint8_t adj = 0u, cy = (c->f & Z80_C) ? 1u : 0u, nh = 0u;
                    if ((c->f & Z80_H) || (a & 0x0Fu) > 0x09u) adj |= 0x06u;
                    if (cy || a > 0x99u) { adj |= 0x60u; cy = 1u; }
                    if (c->f & Z80_N) {
                        nh = ((c->f & Z80_H) && (a & 0x0Fu) < 0x06u) ? 1u : 0u;
                        a = (uint8_t)(a - adj);
                    } else {
                        nh = ((a & 0x0Fu) > 0x09u) ? 1u : 0u;
                        a = (uint8_t)(a + adj);
                    }
                    c->f = (uint8_t)((c->f & Z80_N) | (a & Z80_S) | (a == 0u ? Z80_Z : 0u) |
                                     (nh ? Z80_H : 0u) | z80_parity(a) | (cy ? Z80_C : 0u));
                }
                c->a = a;
#endif
                cyc = 4u; break;
            }
            case 0x2F: c->a = (uint8_t)~c->a; c->f |= c->sm83_mode ? (SM83_N | SM83_H) : (Z80_H | Z80_N); break;
            case 0x37:
                c->f = c->sm83_mode ? (uint8_t)((c->f & SM83_Z) | SM83_C)
                                    : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | Z80_C);
                break;
            case 0x3F:
                c->f = c->sm83_mode ? (uint8_t)((c->f & SM83_Z) | ((c->f & SM83_C) ? 0u : SM83_C))
                                    : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) ^ Z80_C);
                break;
            case 0xD3:
                if (!c->sm83_mode) { z80_io_out(b, (uint16_t)(((uint16_t)c->a << 8) | z80_fetch(c, b)), c->a); cyc = 11u; }
                else cyc = 4u;
                break;
            case 0xDB:
                if (!c->sm83_mode) { c->a = z80_io_in(b, (uint16_t)(((uint16_t)c->a << 8) | z80_fetch(c, b))); cyc = 11u; }
                else cyc = 4u;
                break;
#ifdef UN_COPROC_CPU_XTENSA_ASM
            case 0x07: case 0x0F: case 0x17: case 0x1F:
                un_asm_z80_rot_a(c, (uint8_t)(op >> 3)); break;
#else
            case 0x07: { uint8_t co = (c->a >> 7) & 1u; c->a = (uint8_t)((c->a << 1) | co); c->f = c->sm83_mode ? (uint8_t)(co ? SM83_C : 0u) : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | co); break; }
            case 0x0F: { uint8_t co = c->a & 1u; c->a = (uint8_t)((c->a >> 1) | (co << 7)); c->f = c->sm83_mode ? (uint8_t)(co ? SM83_C : 0u) : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | co); break; }
            case 0x17: { uint8_t ci = z80_get_c(c), co = (c->a >> 7) & 1u; c->a = (uint8_t)((c->a << 1) | ci); c->f = c->sm83_mode ? (uint8_t)(co ? SM83_C : 0u) : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | co); break; }
            case 0x1F: { uint8_t ci = z80_get_c(c), co = c->a & 1u; c->a = (uint8_t)((c->a >> 1) | (ci << 7)); c->f = c->sm83_mode ? (uint8_t)(co ? SM83_C : 0u) : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | co); break; }
#endif
            case 0xE3: if (!c->sm83_mode) { uint16_t t = mem_rd16(b, c->sp); mem_wr16(b, c->sp, z80_hl(c)); c->h = (uint8_t)(t >> 8); c->l = (uint8_t)t; cyc = 19u; } break;
            case 0xF9: c->sp = z80_hl(c); cyc = c->sm83_mode ? 8u : 6u; break;
            case 0xCB: cyc = z80_exec_cb(c, b); break;
            case 0xED: if (c->sm83_mode) { cyc = 4u; break; } cyc = z80_exec_ed(c, b); break;
            case 0xDD: case 0xFD:
                if (c->sm83_mode) { cyc = 4u; break; }
                cyc = z80_exec_idx(c, b, (op == 0xDD) ? &c->ix : &c->iy);
                break;
            default: break;
        }
z80_done:
        if (can_snap && bus_missed(b)) { *c = snap; break; }
        used += cyc;
        if (ext) ext->total_cycles += cyc;
    }
    return used;
}

#if COPROC_ENABLE_68K
/* =========================================================================
 * Motorola 68000 Cycle-Budgeted Core (Big-Endian)
 * SR: T(15) S(13) I2..0(10..8) X(4) N(3) Z(2) V(1) C(0)
 * ========================================================================= */
#define M68_C 0x0001u
#define M68_V 0x0002u
#define M68_Z 0x0004u
#define M68_N 0x0008u
#define M68_X 0x0010u
#define M68_S 0x2000u

static uint32_t m68_mask(int sz) { return sz == 1 ? 0xFFu : (sz == 2 ? 0xFFFFu : 0xFFFFFFFFu); }
static uint32_t m68_msb(int sz)  { return sz == 1 ? 0x80u : (sz == 2 ? 0x8000u : 0x80000000u); }
static int32_t  m68_sext(uint32_t v, int sz) {
    if (sz == 1) return (int32_t)(int8_t)(v & 0xFFu);
    if (sz == 2) return (int32_t)(int16_t)(v & 0xFFFFu);
    return (int32_t)v;
}
static inline uint16_t m68_fetch16(coproc_68k_t *c, coproc_cpu_bus_t *b) {
    uint16_t w = mem_rd16_be(b, c->pc); c->pc += 2u; return w;
}
static inline uint32_t m68_fetch32(coproc_68k_t *c, coproc_cpu_bus_t *b) {
    uint32_t v = mem_rd32_be(b, c->pc); c->pc += 4u; return v;
}
static uint32_t m68_rd_sz(coproc_cpu_bus_t *b, uint32_t addr, int sz) {
    if (sz == 1) return mem_rd(b, addr);
    if (sz == 2) return mem_rd16_be(b, addr);
    return mem_rd32_be(b, addr);
}
static void m68_wr_sz(coproc_cpu_bus_t *b, uint32_t addr, int sz, uint32_t v) {
    if (sz == 1) mem_wr(b, addr, (uint8_t)v);
    else if (sz == 2) mem_wr16_be(b, addr, (uint16_t)v);
    else mem_wr32_be(b, addr, v);
}
static void m68_set_nz(coproc_68k_t *c, uint32_t v, int sz) {
    v &= m68_mask(sz);
    c->sr = (uint16_t)((c->sr & ~(M68_N | M68_Z | M68_V | M68_C)) |
                       (v == 0 ? M68_Z : 0u) | ((v & m68_msb(sz)) ? M68_N : 0u));
}
static void m68_push32(coproc_68k_t *c, coproc_cpu_bus_t *b, uint32_t v) {
    c->a[7] -= 4u; mem_wr32_be(b, c->a[7], v);
}
static uint32_t m68_pop32(coproc_68k_t *c, coproc_cpu_bus_t *b) {
    uint32_t v = mem_rd32_be(b, c->a[7]); c->a[7] += 4u; return v;
}
static void m68_push16(coproc_68k_t *c, coproc_cpu_bus_t *b, uint16_t v) {
    c->a[7] -= 2u; mem_wr16_be(b, c->a[7], v);
}
static uint16_t m68_pop16(coproc_68k_t *c, coproc_cpu_bus_t *b) {
    uint16_t v = mem_rd16_be(b, c->a[7]); c->a[7] += 2u; return v;
}

static int m68_cond(const coproc_68k_t *c, uint8_t cc) {
    int n = (c->sr & M68_N) != 0, z = (c->sr & M68_Z) != 0;
    int v = (c->sr & M68_V) != 0, cy = (c->sr & M68_C) != 0;
    switch (cc & 0x0Fu) {
        case 0: return 1; case 1: return 0; case 2: return !cy && !z; case 3: return cy || z;
        case 4: return !cy; case 5: return cy; case 6: return !z; case 7: return z;
        case 8: return !v; case 9: return v; case 10: return !n; case 11: return n;
        case 12: return n == v; case 13: return n != v; case 14: return !z && (n == v); default: return z || (n != v);
    }
}

/* Effective address resolver (returns address for mem modes; sets *is_reg=1..2 for Dn/An, 3 for imm) */
typedef struct {
    uint8_t  kind; /* 0=mem, 1=Dn, 2=An, 3=imm */
    uint8_t  reg;
    uint32_t addr;
    uint32_t imm;
} m68_ea_t;

static m68_ea_t m68_ea(coproc_68k_t *c, coproc_cpu_bus_t *b, uint8_t mode, uint8_t reg, int sz) {
    m68_ea_t ea; memset(&ea, 0, sizeof(ea));
    ea.reg = reg;
    if (mode == 0) { ea.kind = 1; return ea; }
    if (mode == 1) { ea.kind = 2; return ea; }
    uint32_t step = (sz == 1 && reg != 7) ? 1u : (uint32_t)(sz == 4 ? 4u : 2u);
    switch (mode) {
        case 2: ea.addr = c->a[reg]; break;
        case 3: ea.addr = c->a[reg]; c->a[reg] += step; break;
        case 4: c->a[reg] -= step; ea.addr = c->a[reg]; break;
        case 5: { int16_t d = (int16_t)m68_fetch16(c, b); ea.addr = (uint32_t)((int32_t)c->a[reg] + d); break; }
        case 6: {
            uint16_t ext = m68_fetch16(c, b);
            uint32_t xr = (ext & 0x8000u) ? c->a[(ext >> 12) & 7u] : c->d[(ext >> 12) & 7u];
            int32_t xv = (ext & 0x0800u) ? (int32_t)xr : (int32_t)(int16_t)xr;
            ea.addr = (uint32_t)((int32_t)c->a[reg] + xv + (int8_t)(ext & 0xFFu));
            break;
        }
        case 7:
            switch (reg) {
                case 0: ea.addr = (uint32_t)(int32_t)(int16_t)m68_fetch16(c, b); break;
                case 1: ea.addr = m68_fetch32(c, b); break;
                case 2: { uint32_t base = c->pc; int16_t d = (int16_t)m68_fetch16(c, b); ea.addr = (uint32_t)((int32_t)base + d); break; }
                case 3: {
                    uint32_t base = c->pc; uint16_t ext = m68_fetch16(c, b);
                    uint32_t xr = (ext & 0x8000u) ? c->a[(ext >> 12) & 7u] : c->d[(ext >> 12) & 7u];
                    int32_t xv = (ext & 0x0800u) ? (int32_t)xr : (int32_t)(int16_t)xr;
                    ea.addr = (uint32_t)((int32_t)base + xv + (int8_t)(ext & 0xFFu));
                    break;
                }
                case 4:
                    ea.kind = 3;
                    ea.imm = (sz == 4) ? m68_fetch32(c, b) : (uint32_t)(m68_fetch16(c, b) & m68_mask(sz));
                    break;
                default: break;
            }
            break;
        default: break;
    }
    return ea;
}

static uint32_t m68_ea_rd(coproc_68k_t *c, coproc_cpu_bus_t *b, const m68_ea_t *ea, int sz) {
    if (ea->kind == 1) return c->d[ea->reg] & m68_mask(sz);
    if (ea->kind == 2) return c->a[ea->reg] & m68_mask(sz);
    if (ea->kind == 3) return ea->imm & m68_mask(sz);
    return m68_rd_sz(b, ea->addr, sz);
}

static void m68_ea_wr(coproc_68k_t *c, coproc_cpu_bus_t *b, const m68_ea_t *ea, int sz, uint32_t v) {
    uint32_t mk = m68_mask(sz);
    if (ea->kind == 1) c->d[ea->reg] = (c->d[ea->reg] & ~mk) | (v & mk);
    else if (ea->kind == 2) c->a[ea->reg] = (uint32_t)m68_sext(v, sz);
    else if (ea->kind == 0) m68_wr_sz(b, ea->addr, sz, v & mk);
}

static uint32_t m68_add(coproc_68k_t *c, uint32_t dst, uint32_t src, int sz, int set_x) {
    uint32_t mk = m68_mask(sz), msb = m68_msb(sz);
    dst &= mk; src &= mk;
    uint64_t sum = (uint64_t)dst + src;
    uint32_t r = (uint32_t)sum & mk;
    uint16_t f = (uint16_t)((r == 0 ? M68_Z : 0u) | ((r & msb) ? M68_N : 0u) |
                            ((~(dst ^ src) & (dst ^ r) & msb) ? M68_V : 0u) |
                            (sum > mk ? M68_C : 0u));
    c->sr = (uint16_t)((c->sr & (uint16_t)~(M68_N | M68_Z | M68_V | M68_C | (set_x ? M68_X : 0u))) |
                       f | ((set_x && (f & M68_C)) ? M68_X : 0u));
    return r;
}

static uint32_t m68_sub(coproc_68k_t *c, uint32_t dst, uint32_t src, int sz, int set_x) {
    uint32_t mk = m68_mask(sz), msb = m68_msb(sz);
    dst &= mk; src &= mk;
    uint32_t r = (dst - src) & mk;
    uint16_t f = (uint16_t)((r == 0 ? M68_Z : 0u) | ((r & msb) ? M68_N : 0u) |
                            (((dst ^ src) & (dst ^ r) & msb) ? M68_V : 0u) |
                            (dst < src ? M68_C : 0u));
    c->sr = (uint16_t)((c->sr & (uint16_t)~(M68_N | M68_Z | M68_V | M68_C | (set_x ? M68_X : 0u))) |
                       f | ((set_x && (f & M68_C)) ? M68_X : 0u));
    return r;
}

static uint32_t m68_shift(coproc_68k_t *c, uint32_t v, int sz, uint8_t kind, uint8_t left, uint32_t cnt) {
    uint32_t mk = m68_mask(sz), msb = m68_msb(sz), bits = (uint32_t)(sz * 8);
    v &= mk; cnt &= 63u;
    uint16_t cy = 0;
    for (uint32_t i = 0; i < cnt; i++) {
        if (left) {
            cy = (v & msb) ? 1u : 0u;
            v = ((v << 1) | ((kind == 3u) ? cy : 0u)) & mk;
        } else {
            cy = (v & 1u) ? 1u : 0u;
            uint32_t top = (kind == 0u && (v & msb)) ? msb : ((kind == 3u && cy) ? msb : 0u);
            v = ((v >> 1) | top) & mk;
        }
    }
    c->sr = (uint16_t)((c->sr & ~(M68_N | M68_Z | M68_V | M68_C | (cnt ? M68_X : 0u))) |
                       (v == 0 ? M68_Z : 0u) | ((v & msb) ? M68_N : 0u) |
                       (cy ? M68_C : 0u) | ((cnt && cy && kind != 3u) ? M68_X : 0u));
    (void)bits;
    return v;
}

void coproc_68k_reset(coproc_68k_t *c, coproc_cpu_bus_t *bus,
                      uint32_t init_pc, uint32_t init_sp) {
    memset(c, 0, sizeof(*c));
    c->sr = M68_S | 0x0700u;
    if (init_pc == 0xFFFFu && bus && bus->mem && (bus->mem_sz >= 8u || (bus->pager && bus->pager->mode != COPROC_PAGER_OFF))) {
        c->a[7] = mem_rd32_be(bus, 0u);
        c->pc   = mem_rd32_be(bus, 4u);
    } else {
        c->pc   = init_pc;
        c->a[7] = init_sp ? init_sp : 0x0FFCu;
    }
    c->ssp = c->a[7];
}

uint32_t coproc_68k_step(coproc_68k_t *c, coproc_cpu_bus_t *b, uint32_t budget) {
    uint32_t used = 0;
    if (!b || !b->mem || !b->mem_sz || c->halted) return 0;
    bus_prepare_fast(b);
    const int can_snap = (b->pager && b->pager->mode != COPROC_PAGER_OFF) ||
                         (b->ext && b->ext->io_mode == COPROC_IO_HOOK_TRAP);
    coproc_68k_t snap = *c;

    while (used < budget && !c->halted && !bus_missed(b)) {
        if (can_snap) snap = *c;
        uint8_t ipl = (uint8_t)((c->sr >> 8) & 7u);
        if (c->nmi_pending || (c->irq_pending && c->irq_level > ipl)) {
            uint8_t lvl = c->nmi_pending ? 7u : c->irq_level;
            c->nmi_pending = 0; c->irq_pending = 0;
            uint16_t old_sr = c->sr;
            c->sr = (uint16_t)((c->sr | M68_S) & (uint16_t)~0x0700u) | (uint16_t)((uint16_t)lvl << 8);
            m68_push32(c, b, c->pc);
            m68_push16(c, b, old_sr);
            c->pc = mem_rd32_be(b, (uint32_t)(24u + lvl) * 4u);
            if (can_snap && bus_missed(b)) { *c = snap; break; }
            used += 44u; continue;
        }

        uint16_t op = m68_fetch16(c, b);
        if (can_snap && bus_missed(b)) { *c = snap; break; }
        uint8_t grp = (uint8_t)(op >> 12);
        uint8_t rx = (uint8_t)((op >> 9) & 7u);
        uint8_t opm = (uint8_t)((op >> 6) & 7u);
        uint8_t mode = (uint8_t)((op >> 3) & 7u);
        uint8_t reg = (uint8_t)(op & 7u);
        uint32_t cyc = 4u;

        switch (grp) {
            case 0x0: { /* Immediate / Bit ops */
                if (opm >= 4u && (op & 0x0100u)) { /* BTST/BCHG/BCLR/BSET Dn,<ea> */
                    m68_ea_t ea = m68_ea(c, b, mode, reg, mode == 0 ? 4 : 1);
                    uint32_t bit = c->d[rx] & (mode == 0 ? 31u : 7u);
                    uint32_t v = m68_ea_rd(c, b, &ea, mode == 0 ? 4 : 1);
                    uint32_t bm = 1u << bit;
                    c->sr = (uint16_t)((c->sr & ~M68_Z) | ((v & bm) == 0 ? M68_Z : 0u));
                    if (opm == 5u) m68_ea_wr(c, b, &ea, mode == 0 ? 4 : 1, v ^ bm);
                    else if (opm == 6u) m68_ea_wr(c, b, &ea, mode == 0 ? 4 : 1, v & ~bm);
                    else if (opm == 7u) m68_ea_wr(c, b, &ea, mode == 0 ? 4 : 1, v | bm);
                    cyc = 8u;
                } else if (rx == 4u && !(op & 0x0100u)) { /* BTST/BCHG/BCLR/BSET #imm,<ea> */
                    uint16_t bit = m68_fetch16(c, b) & (mode == 0 ? 31u : 7u);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, mode == 0 ? 4 : 1);
                    uint32_t v = m68_ea_rd(c, b, &ea, mode == 0 ? 4 : 1);
                    uint32_t bm = 1u << bit;
                    c->sr = (uint16_t)((c->sr & ~M68_Z) | ((v & bm) == 0 ? M68_Z : 0u));
                    if (opm == 1u) m68_ea_wr(c, b, &ea, mode == 0 ? 4 : 1, v ^ bm);
                    else if (opm == 2u) m68_ea_wr(c, b, &ea, mode == 0 ? 4 : 1, v & ~bm);
                    else if (opm == 3u) m68_ea_wr(c, b, &ea, mode == 0 ? 4 : 1, v | bm);
                    cyc = 10u;
                } else { /* ORI/ANDI/SUBI/ADDI/EORI/CMPI */
                    int sz = opm == 0 ? 1 : (opm == 1 ? 2 : 4);
                    uint32_t imm = (sz == 4) ? m68_fetch32(c, b) : (uint32_t)(m68_fetch16(c, b) & m68_mask(sz));
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    uint32_t d = m68_ea_rd(c, b, &ea, sz);
                    if (rx == 0) { d |= imm; m68_set_nz(c, d, sz); m68_ea_wr(c, b, &ea, sz, d); }
                    else if (rx == 1) { d &= imm; m68_set_nz(c, d, sz); m68_ea_wr(c, b, &ea, sz, d); }
                    else if (rx == 2) m68_ea_wr(c, b, &ea, sz, m68_sub(c, d, imm, sz, 1));
                    else if (rx == 3) m68_ea_wr(c, b, &ea, sz, m68_add(c, d, imm, sz, 1));
                    else if (rx == 5) { d ^= imm; m68_set_nz(c, d, sz); m68_ea_wr(c, b, &ea, sz, d); }
                    else if (rx == 6) (void)m68_sub(c, d, imm, sz, 0);
                    cyc = 8u;
                }
                break;
            }
            case 0x1: case 0x2: case 0x3: { /* MOVE / MOVEA */
                int sz = (grp == 1) ? 1 : (grp == 3 ? 2 : 4);
                m68_ea_t src = m68_ea(c, b, mode, reg, sz);
                uint32_t v = m68_ea_rd(c, b, &src, sz);
                uint8_t dmode = opm;
                m68_ea_t dst = m68_ea(c, b, dmode, rx, sz);
                if (dmode == 1) {
                    c->a[rx] = (uint32_t)m68_sext(v, sz); /* MOVEA does not affect flags */
                } else {
                    m68_set_nz(c, v, sz);
                    m68_ea_wr(c, b, &dst, sz, v);
                }
                cyc = (sz == 4) ? 8u : 4u;
                break;
            }
            case 0x4: { /* Misc */
                if (op == 0x4E71u) break; /* NOP */
                if (op == 0x4E72u) { c->sr = m68_fetch16(c, b); c->halted = 1; cyc = 4u; break; } /* STOP */
                if (op == 0x4E73u) { c->sr = m68_pop16(c, b); c->pc = m68_pop32(c, b); cyc = 20u; break; } /* RTE */
                if (op == 0x4E75u) { c->pc = m68_pop32(c, b); cyc = 16u; break; } /* RTS */
                if ((op & 0xFFF0u) == 0x4E40u) { /* TRAP #n */
                    uint16_t old_sr = c->sr; c->sr |= M68_S;
                    m68_push32(c, b, c->pc); m68_push16(c, b, old_sr);
                    uint32_t vec = mem_rd32_be(b, (uint32_t)(32u + (op & 0x0Fu)) * 4u);
                    if (vec) c->pc = vec; else c->halted = 1;
                    cyc = 34u; break;
                }
                if ((op & 0xFFF8u) == 0x4E50u) { /* LINK An,#d16 */
                    int16_t d = (int16_t)m68_fetch16(c, b);
                    m68_push32(c, b, c->a[reg]); c->a[reg] = c->a[7];
                    c->a[7] = (uint32_t)((int32_t)c->a[7] + d); cyc = 16u; break;
                }
                if ((op & 0xFFF8u) == 0x4E58u) { /* UNLK An */
                    c->a[7] = c->a[reg]; c->a[reg] = m68_pop32(c, b); cyc = 12u; break;
                }
                if ((op & 0xFFC0u) == 0x4E80u) { /* JSR */
                    m68_ea_t ea = m68_ea(c, b, mode, reg, 4);
                    m68_push32(c, b, c->pc); c->pc = ea.addr; cyc = 16u; break;
                }
                if ((op & 0xFFC0u) == 0x4EC0u) { /* JMP */
                    m68_ea_t ea = m68_ea(c, b, mode, reg, 4); c->pc = ea.addr; cyc = 8u; break;
                }
                if ((op & 0xFFC0u) == 0x4840u && mode == 0) { /* SWAP Dn */
                    c->d[reg] = (c->d[reg] >> 16) | (c->d[reg] << 16); m68_set_nz(c, c->d[reg], 4); break;
                }
                if ((op & 0xFFC0u) == 0x4840u) { /* PEA */
                    m68_ea_t ea = m68_ea(c, b, mode, reg, 4); m68_push32(c, b, ea.addr); cyc = 12u; break;
                }
                if ((op & 0xFFB8u) == 0x4880u) { /* EXT.W / EXT.L */
                    int sz = (op & 0x0040u) ? 4 : 2;
                    uint32_t v = (sz == 2) ? (uint32_t)(int16_t)(int8_t)c->d[reg] : (uint32_t)(int32_t)(int16_t)c->d[reg];
                    uint32_t mk = m68_mask(sz);
                    c->d[reg] = (c->d[reg] & ~mk) | (v & mk);
                    m68_set_nz(c, v, sz); break;
                }
                if (opm == 7u) { /* LEA <ea>,An */
                    m68_ea_t ea = m68_ea(c, b, mode, reg, 4); c->a[rx] = ea.addr; cyc = 8u; break;
                }
                if ((op & 0xFB80u) == 0x4880u) { /* MOVEM.W/L */
                    int sz = (op & 0x0040u) ? 4 : 2;
                    int to_mem = ((op & 0x0400u) == 0);
                    uint16_t mask = m68_fetch16(c, b);
                    if (to_mem && mode == 4) {
                        for (int i = 0; i < 16; i++) {
                            if (mask & (1u << i)) {
                                int rn = 15 - i;
                                uint32_t val = (rn < 8) ? c->d[rn] : c->a[rn - 8];
                                c->a[reg] -= (uint32_t)sz;
                                m68_wr_sz(b, c->a[reg], sz, val);
                            }
                        }
                    } else if (!to_mem && mode == 3) {
                        for (int i = 0; i < 16; i++) {
                            if (mask & (1u << i)) {
                                uint32_t val = m68_rd_sz(b, c->a[reg], sz);
                                c->a[reg] += (uint32_t)sz;
                                if (i < 8) c->d[i] = val; else c->a[i - 8] = (uint32_t)m68_sext(val, sz);
                            }
                        }
                    } else {
                        m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                        uint32_t addr = ea.addr;
                        for (int i = 0; i < 16; i++) {
                            if (mask & (1u << i)) {
                                if (to_mem) {
                                    uint32_t val = (i < 8) ? c->d[i] : c->a[i - 8];
                                    m68_wr_sz(b, addr, sz, val);
                                } else {
                                    uint32_t val = m68_rd_sz(b, addr, sz);
                                    if (i < 8) c->d[i] = val; else c->a[i - 8] = (uint32_t)m68_sext(val, sz);
                                }
                                addr += (uint32_t)sz;
                            }
                        }
                    }
                    cyc = 16u; break;
                }
                if (rx == 1u && opm < 3u) { /* CLR */
                    int sz = opm == 0 ? 1 : (opm == 1 ? 2 : 4);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz); m68_ea_wr(c, b, &ea, sz, 0); m68_set_nz(c, 0, sz); break;
                }
                if (rx == 2u && opm < 3u) { /* NEG */
                    int sz = opm == 0 ? 1 : (opm == 1 ? 2 : 4);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    m68_ea_wr(c, b, &ea, sz, m68_sub(c, 0, m68_ea_rd(c, b, &ea, sz), sz, 1)); break;
                }
                if (rx == 3u && opm < 3u) { /* NOT */
                    int sz = opm == 0 ? 1 : (opm == 1 ? 2 : 4);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    uint32_t v = ~m68_ea_rd(c, b, &ea, sz) & m68_mask(sz);
                    m68_set_nz(c, v, sz); m68_ea_wr(c, b, &ea, sz, v); break;
                }
                if (rx == 5u && opm < 3u) { /* TST */
                    int sz = opm == 0 ? 1 : (opm == 1 ? 2 : 4);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    m68_set_nz(c, m68_ea_rd(c, b, &ea, sz), sz); break;
                }
                if ((op & 0xFFC0u) == 0x44C0u) { /* MOVE <ea>,CCR */
                    m68_ea_t ea = m68_ea(c, b, mode, reg, 2);
                    c->sr = (uint16_t)((c->sr & 0xFF00u) | (m68_ea_rd(c, b, &ea, 2) & 0x00FFu)); break;
                }
                if ((op & 0xFFC0u) == 0x40C0u) { /* MOVE SR,<ea> */
                    m68_ea_t ea = m68_ea(c, b, mode, reg, 2); m68_ea_wr(c, b, &ea, 2, c->sr); break;
                }
                break;
            }
            case 0x5: { /* ADDQ / SUBQ / Scc / DBcc */
                uint8_t cc = (uint8_t)((op >> 8) & 0x0Fu);
                if (opm == 3u || opm == 7u) {
                    if (mode == 1) { /* DBcc Dn,d16 */
                        uint32_t base = c->pc;
                        int16_t d = (int16_t)m68_fetch16(c, b);
                        if (!m68_cond(c, cc)) {
                            uint16_t lo = (uint16_t)((c->d[reg] & 0xFFFFu) - 1u);
                            c->d[reg] = (c->d[reg] & 0xFFFF0000u) | lo;
                            if (lo != 0xFFFFu) { c->pc = (uint32_t)((int32_t)base + d); cyc = 10u; }
                            else cyc = 14u;
                        } else cyc = 12u;
                    } else { /* Scc */
                        m68_ea_t ea = m68_ea(c, b, mode, reg, 1);
                        m68_ea_wr(c, b, &ea, 1, m68_cond(c, cc) ? 0xFFu : 0x00u);
                    }
                } else {
                    int sz = (opm & 3u) == 0 ? 1 : ((opm & 3u) == 1 ? 2 : 4);
                    uint32_t q = rx ? rx : 8u;
                    int is_sub = (opm & 4u) != 0;
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    if (mode == 1) {
                        c->a[reg] = is_sub ? (c->a[reg] - q) : (c->a[reg] + q);
                    } else {
                        uint32_t d = m68_ea_rd(c, b, &ea, sz);
                        m68_ea_wr(c, b, &ea, sz, is_sub ? m68_sub(c, d, q, sz, 1) : m68_add(c, d, q, sz, 1));
                    }
                }
                break;
            }
            case 0x6: { /* Bcc / BRA / BSR */
                uint8_t cc = (uint8_t)((op >> 8) & 0x0Fu);
                uint32_t base = c->pc;
                int8_t d8 = (int8_t)(op & 0xFFu);
                int32_t disp = (d8 == 0) ? (int32_t)(int16_t)m68_fetch16(c, b) : (int32_t)d8;
                if (cc == 1u) { /* BSR */
                    m68_push32(c, b, c->pc); c->pc = (uint32_t)((int32_t)base + disp); cyc = 18u;
                } else if (m68_cond(c, cc)) {
                    c->pc = (uint32_t)((int32_t)base + disp); cyc = 10u;
                } else cyc = 8u;
                break;
            }
            case 0x7: /* MOVEQ */
                c->d[rx] = (uint32_t)(int32_t)(int8_t)(op & 0xFFu);
                m68_set_nz(c, c->d[rx], 4);
                break;
            case 0x8: case 0xC: { /* OR/DIVU/DIVS or AND/MULU/MULS/EXG */
                int is_and = (grp == 0xC);
                if (opm == 3u || opm == 7u) {
                    m68_ea_t ea = m68_ea(c, b, mode, reg, 2);
                    uint32_t s = m68_ea_rd(c, b, &ea, 2);
                    if (is_and) {
                        uint32_t r = (opm == 3u) ? ((c->d[rx] & 0xFFFFu) * (s & 0xFFFFu))
                                                 : (uint32_t)((int32_t)(int16_t)c->d[rx] * (int32_t)(int16_t)s);
                        c->d[rx] = r; m68_set_nz(c, r, 4); cyc = 40u;
                    } else if (s != 0) {
                        if (opm == 3u) {
                            uint32_t q = c->d[rx] / s, rm = c->d[rx] % s;
                            c->d[rx] = (rm << 16) | (q & 0xFFFFu); m68_set_nz(c, q, 2);
                        } else {
                            int32_t q = (int32_t)c->d[rx] / (int32_t)(int16_t)s;
                            int32_t rm = (int32_t)c->d[rx] % (int32_t)(int16_t)s;
                            c->d[rx] = (((uint32_t)rm & 0xFFFFu) << 16) | ((uint32_t)q & 0xFFFFu);
                            m68_set_nz(c, (uint32_t)q, 2);
                        }
                        cyc = 80u;
                    }
                } else if (is_and && (op & 0x0130u) == 0x0100u && (opm == 5u || opm == 6u || opm == 7u)) {
                    uint32_t t;
                    if (opm == 5u) { t = c->d[rx]; c->d[rx] = c->d[reg]; c->d[reg] = t; }
                    else if (opm == 6u) { t = c->a[rx]; c->a[rx] = c->a[reg]; c->a[reg] = t; }
                    else { t = c->d[rx]; c->d[rx] = c->a[reg]; c->a[reg] = t; }
                } else {
                    int sz = (opm & 3u) == 0 ? 1 : ((opm & 3u) == 1 ? 2 : 4);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    uint32_t v = m68_ea_rd(c, b, &ea, sz);
                    if (opm < 4u) {
                        uint32_t mk = m68_mask(sz);
                        uint32_t r = is_and ? (c->d[rx] & v) : (c->d[rx] | v);
                        c->d[rx] = (c->d[rx] & ~mk) | (r & mk); m68_set_nz(c, r, sz);
                    } else {
                        uint32_t r = is_and ? (v & c->d[rx]) : (v | c->d[rx]);
                        m68_set_nz(c, r, sz); m68_ea_wr(c, b, &ea, sz, r);
                    }
                }
                break;
            }
            case 0x9: case 0xD: { /* SUB/SUBA or ADD/ADDA */
                int is_add = (grp == 0xD);
                if (opm == 3u || opm == 7u) {
                    int sz = (opm == 3u) ? 2 : 4;
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    int32_t sv = m68_sext(m68_ea_rd(c, b, &ea, sz), sz);
                    c->a[rx] = is_add ? (uint32_t)((int32_t)c->a[rx] + sv) : (uint32_t)((int32_t)c->a[rx] - sv);
                } else {
                    int sz = (opm & 3u) == 0 ? 1 : ((opm & 3u) == 1 ? 2 : 4);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    uint32_t v = m68_ea_rd(c, b, &ea, sz);
                    if (opm < 4u) {
                        uint32_t mk = m68_mask(sz);
                        uint32_t r = is_add ? m68_add(c, c->d[rx], v, sz, 1) : m68_sub(c, c->d[rx], v, sz, 1);
                        c->d[rx] = (c->d[rx] & ~mk) | (r & mk);
                    } else {
                        uint32_t r = is_add ? m68_add(c, v, c->d[rx], sz, 1) : m68_sub(c, v, c->d[rx], sz, 1);
                        m68_ea_wr(c, b, &ea, sz, r);
                    }
                }
                break;
            }
            case 0xB: { /* CMP / CMPA / EOR */
                if (opm == 3u || opm == 7u) {
                    int sz = (opm == 3u) ? 2 : 4;
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    (void)m68_sub(c, c->a[rx], (uint32_t)m68_sext(m68_ea_rd(c, b, &ea, sz), sz), 4, 0);
                } else if (opm < 3u) {
                    int sz = opm == 0 ? 1 : (opm == 1 ? 2 : 4);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    (void)m68_sub(c, c->d[rx], m68_ea_rd(c, b, &ea, sz), sz, 0);
                } else {
                    int sz = (opm & 3u) == 0 ? 1 : ((opm & 3u) == 1 ? 2 : 4);
                    m68_ea_t ea = m68_ea(c, b, mode, reg, sz);
                    uint32_t r = (m68_ea_rd(c, b, &ea, sz) ^ c->d[rx]) & m68_mask(sz);
                    m68_set_nz(c, r, sz); m68_ea_wr(c, b, &ea, sz, r);
                }
                break;
            }
            case 0xE: { /* Shifts / Rotates */
                uint8_t left = (uint8_t)((op >> 8) & 1u);
                if ((opm & 3u) == 3u) {
                    uint8_t kind = rx;
                    m68_ea_t ea = m68_ea(c, b, mode, reg, 2);
                    uint32_t r = m68_shift(c, m68_ea_rd(c, b, &ea, 2), 2, kind, left, 1u);
                    m68_ea_wr(c, b, &ea, 2, r);
                } else {
                    int sz = (opm & 3u) == 0 ? 1 : ((opm & 3u) == 1 ? 2 : 4);
                    uint8_t kind = (uint8_t)((op >> 3) & 3u);
                    uint32_t cnt = (op & 0x0020u) ? (c->d[rx] & 63u) : (rx ? rx : 8u);
                    uint32_t mk = m68_mask(sz);
                    uint32_t r = m68_shift(c, c->d[reg], sz, kind, left, cnt);
                    c->d[reg] = (c->d[reg] & ~mk) | (r & mk);
                    cyc = 6u + cnt * 2u;
                }
                break;
            }
            default: break;
        }
        if (can_snap && bus_missed(b)) { *c = snap; break; }
        used += cyc;
    }
    return used;
}

#endif /* COPROC_ENABLE_68K */

/* =========================================================================
 * General Instrument CP1610 16-bit Word-Addressed Core (Mattel Intellivision)
 * Flags: S(0x80), Z(0x40), O(0x20), C(0x10). R6=SP (grows upward), R7=PC.
 * ========================================================================= */
#define CP16_S 0x80u
#define CP16_Z 0x40u
#define CP16_O 0x20u
#define CP16_C 0x10u

static int cp16_is_io_hooked(const coproc_cpu_ext_t *ext, uint16_t waddr) {
    if (!ext || ext->io_mode != COPROC_IO_HOOK_VM) return 0;
    if (waddr < ext->io_lo || waddr > ext->io_hi) return 0;
    if ((ext->io_flags & COPROC_IO_HOOK_FLAG_INTV_SPLIT) &&
        waddr >= 0x0100u && waddr <= 0x01EFu) return 0;
    return 1;
}

static uint16_t cp16_rd16(coproc_cpu_bus_t *b, uint16_t waddr) {
    coproc_cpu_ext_t *ext = b->ext;
    if (cp16_is_io_hooked(ext, waddr)) {
        return io_hook_run_vm16(ext, waddr, 0u, 0u);
    }
    if (ext && ext->mem_map_enabled) {
        uint8_t page = (uint8_t)(waddr >> 12);
        uint16_t woff = (uint16_t)(waddr & 0x0FFFu);
        const coproc_mem_region_t *r = &ext->mem_map[page];
        if (r->kind == COPROC_MAP_ARENA_RW || r->kind == COPROC_MAP_ARENA_RO) {
            uint16_t boff = (uint16_t)(woff * 2u);
            uint32_t lim = r->limit_bytes ? (uint32_t)r->limit_bytes : 8192u;
            if ((uint32_t)boff + 2u <= lim && ext->slot_ptr_cb) {
                uint16_t ssz = 0;
                uint8_t *sm = ext->slot_ptr_cb(ext->cb_ctx, r->slot_id, &ssz);
                if (sm && (uint32_t)r->slot_off + boff + 2u <= ssz) {
                    const uint8_t *p = sm + r->slot_off + boff;
                    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
                }
            }
            return (uint16_t)((uint16_t)r->fill_byte | ((uint16_t)r->fill_byte << 8));
        }
        if (r->kind == COPROC_MAP_ARENA_RW8) {
            uint32_t lim = r->limit_bytes ? (uint32_t)r->limit_bytes : 4096u;
            if (woff < lim && ext->slot_ptr_cb) {
                uint16_t ssz = 0;
                uint8_t *sm = ext->slot_ptr_cb(ext->cb_ctx, r->slot_id, &ssz);
                if (sm && (uint32_t)r->slot_off + woff < ssz) {
                    return (uint16_t)sm[r->slot_off + woff];
                }
            }
            return (uint16_t)r->fill_byte;
        }
        if (r->kind == COPROC_MAP_FLASH_RO) {
            if (b->flash_read_fn && ext->flash_cache) {
                uint32_t byte_off = ((uint32_t)r->slot_off << 12) + (uint32_t)woff * 2u;
                uint8_t *p = flash_cache_fetch(b, ext, byte_off);
                if (!p) return 0xFFFFu;
                return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
            }
            return 0xFFFFu;
        }
        return (uint16_t)((uint16_t)r->fill_byte | ((uint16_t)r->fill_byte << 8));
    }
    uint32_t boff = (uint32_t)waddr * 2u;
    if (b->mem && boff + 2u <= b->mem_sz) {
        return (uint16_t)((uint16_t)b->mem[boff] | ((uint16_t)b->mem[boff + 1u] << 8));
    }
    return 0xFFFFu;
}

static void cp16_wr16(coproc_cpu_bus_t *b, uint16_t waddr, uint16_t val) {
    coproc_cpu_ext_t *ext = b->ext;
    if (cp16_is_io_hooked(ext, waddr)) {
        (void)io_hook_run_vm16(ext, waddr, val, 1u);
        return;
    }
    if (ext && ext->mem_map_enabled) {
        uint8_t page = (uint8_t)(waddr >> 12);
        uint16_t woff = (uint16_t)(waddr & 0x0FFFu);
        const coproc_mem_region_t *r = &ext->mem_map[page];
        if (r->kind == COPROC_MAP_ARENA_RW) {
            uint16_t boff = (uint16_t)(woff * 2u);
            uint32_t lim = r->limit_bytes ? (uint32_t)r->limit_bytes : 8192u;
            if ((uint32_t)boff + 2u <= lim && ext->slot_ptr_cb) {
                uint16_t ssz = 0;
                uint8_t *sm = ext->slot_ptr_cb(ext->cb_ctx, r->slot_id, &ssz);
                if (sm && (uint32_t)r->slot_off + boff + 2u <= ssz) {
                    /* Intellivision scratchpad $0100-$01EF is 8-bit wide */
                    if (waddr >= 0x0100u && waddr <= 0x01EFu) val &= 0x00FFu;
                    sm[r->slot_off + boff] = (uint8_t)(val & 0xFFu);
                    sm[r->slot_off + boff + 1u] = (uint8_t)(val >> 8);
                }
            }
        } else if (r->kind == COPROC_MAP_ARENA_RW8) {
            uint32_t lim = r->limit_bytes ? (uint32_t)r->limit_bytes : 4096u;
            uint32_t ro_lim = (uint32_t)r->reserved * 256u;
            if (woff >= ro_lim && woff < lim && ext->slot_ptr_cb) {
                uint16_t ssz = 0;
                uint8_t *sm = ext->slot_ptr_cb(ext->cb_ctx, r->slot_id, &ssz);
                if (sm && (uint32_t)r->slot_off + woff < ssz) {
                    sm[r->slot_off + woff] = (uint8_t)(val & 0xFFu);
                }
            }
        }
        return;
    }
    uint32_t boff = (uint32_t)waddr * 2u;
    if (b->mem && boff + 2u <= b->mem_sz) {
        b->mem[boff] = (uint8_t)(val & 0xFFu);
        b->mem[boff + 1u] = (uint8_t)(val >> 8);
    }
}

static inline void cp16_set_sz(coproc_cp1610_t *c, uint16_t v) {
    c->flags = (uint8_t)((c->flags & ~(CP16_S | CP16_Z)) |
                         ((v & 0x8000u) ? CP16_S : 0u) |
                         ((v == 0u) ? CP16_Z : 0u));
}

#ifdef UN_COPROC_CPU_XTENSA_ASM
#define cp16_add(c, a, b) un_asm_cp16_addsub((c), (a), (b), 0u)
#define cp16_sub(c, a, b) un_asm_cp16_addsub((c), (a), (b), 1u)
#else
static inline uint16_t cp16_add(coproc_cp1610_t *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + (uint32_t)b;
    uint16_t r16 = (uint16_t)r;
    uint8_t f = 0u;
    if (r16 & 0x8000u) f |= CP16_S;
    if (r16 == 0u)     f |= CP16_Z;
    if ((~(a ^ b) & (a ^ r16)) & 0x8000u) f |= CP16_O;
    if (r >= 0x10000u) f |= CP16_C;
    c->flags = f;
    return r16;
}

static inline uint16_t cp16_sub(coproc_cp1610_t *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + (uint32_t)(uint16_t)(~b) + 1u;
    uint16_t r16 = (uint16_t)r;
    uint8_t f = 0u;
    if (r16 & 0x8000u) f |= CP16_S;
    if (r16 == 0u)     f |= CP16_Z;
    if (((a ^ b) & (a ^ r16)) & 0x8000u) f |= CP16_O;
    if (r >= 0x10000u) f |= CP16_C;
    c->flags = f;
    return r16;
}
#endif

void coproc_cp1610_reset(coproc_cp1610_t *c, uint16_t init_pc, uint16_t init_sp) {
    memset(c, 0, sizeof(*c));
    c->r[6] = init_sp ? init_sp : 0x02F1u;
    c->r[7] = init_pc ? init_pc : 0x1000u;
}

uint32_t coproc_cp1610_step(coproc_cp1610_t *c, coproc_cpu_bus_t *b, uint32_t budget) {
    uint32_t used = 0u;
    coproc_cpu_ext_t *ext = b ? b->ext : NULL;
    if (!b || ((!b->mem || !b->mem_sz) && !(ext && ext->mem_map_enabled))) return 0u;

    while (used < budget) {
        if (ext) {
            if (ext->stop_reason) break;
            if (ext->io_mode == COPROC_IO_HOOK_VM && ext->io_next_event != 0u &&
                (int32_t)(ext->total_cycles - ext->io_next_event) >= 0) {
                (void)io_hook_run_vm16(ext, 0u, 0u, 2u);
                if (ext->stop_reason) break;
            }
            if (ext->io_nmi_edge) {
                ext->io_nmi_edge = 0u;
                c->int_pending = 1u;
            }
        }
        if (c->int_pending && c->ie && !c->sdbd && !c->non_int) {
            c->int_pending = 0u;
            c->ie = 0u;
            c->halted = 0u;
            cp16_wr16(b, c->r[6]++, c->r[7]);
            c->r[7] = 0x1004u;
            used += 12u;
            if (ext) ext->total_cycles += 12u;
            continue;
        }
        if (c->halted) {
            if (ext && ext->io_mode == COPROC_IO_HOOK_VM && ext->io_next_event != 0u) {
                int32_t rem_ev = (int32_t)(ext->io_next_event - ext->total_cycles);
                uint32_t rem_bud = budget - used;
                uint32_t adv = (rem_ev > 0 && (uint32_t)rem_ev < rem_bud) ? (uint32_t)rem_ev : rem_bud;
                if (adv < 4u) adv = 4u;
                used += adv;
                ext->total_cycles += adv;
                continue;
            }
            break;
        }

        uint8_t was_sdbd = c->sdbd;
        c->sdbd = 0u;
        c->non_int = 0u;

        uint16_t op = (uint16_t)(cp16_rd16(b, c->r[7]++) & 0x03FFu);
        uint32_t cyc = 6u;

        if (op < 0x0008u) {
            switch (op) {
                case 0x0000u: /* HLT */
                    c->halted = 1u; cyc = 4u; break;
                case 0x0001u: /* SDBD */
                    c->sdbd = 1u; c->non_int = 1u; cyc = 4u; break;
                case 0x0002u: /* EIS */
                    c->ie = 1u; c->non_int = 1u; cyc = 4u; break;
                case 0x0003u: /* DIS */
                    c->ie = 0u; c->non_int = 1u; cyc = 4u; break;
                case 0x0004u: { /* J / JE / JD / JSR / JSRE / JSRD */
                    uint16_t w1 = cp16_rd16(b, c->r[7]++);
                    uint16_t w2 = cp16_rd16(b, c->r[7]++);
                    uint8_t bb = (uint8_t)((w1 >> 8) & 3u);
                    uint8_t ii = (uint8_t)(w1 & 3u);
                    uint16_t target = (uint16_t)((((w1 >> 2) & 0x003Fu) << 10) | (w2 & 0x03FFu));
                    if (bb == 0u) c->r[4] = c->r[7];
                    else if (bb == 1u) c->r[5] = c->r[7];
                    else if (bb == 2u) c->r[6] = c->r[7];
                    if (ii == 1u) c->ie = 1u;
                    else if (ii == 2u) c->ie = 0u;
                    c->r[7] = target;
                    cyc = 12u;
                    break;
                }
                case 0x0005u: /* TCI */
                    cyc = 4u; break;
                case 0x0006u: /* CLRC */
                    c->flags &= (uint8_t)~CP16_C; cyc = 4u; break;
                case 0x0007u: /* SETC */
                    c->flags |= CP16_C; cyc = 4u; break;
            }
        } else if (op < 0x0040u) {
            uint8_t d = (uint8_t)(op & 7u);
            switch (op >> 3) {
                case 1u: /* INCR */
                    c->r[d]++; cp16_set_sz(c, c->r[d]); cyc = (d == 7u) ? 7u : 6u; break;
                case 2u: /* DECR */
                    c->r[d]--; cp16_set_sz(c, c->r[d]); cyc = (d == 7u) ? 7u : 6u; break;
                case 3u: /* COMR */
                    c->r[d] = (uint16_t)~c->r[d]; cp16_set_sz(c, c->r[d]); cyc = (d == 7u) ? 7u : 6u; break;
                case 4u: /* NEGR */
                    c->r[d] = cp16_sub(c, 0u, c->r[d]); cyc = (d == 7u) ? 7u : 6u; break;
                case 5u: /* ADCR */
                    c->r[d] = cp16_add(c, c->r[d], (c->flags & CP16_C) ? 1u : 0u); cyc = (d == 7u) ? 7u : 6u; break;
                case 6u: /* GSWD (d=0..3) / NOP (4,5) / SIN (6,7) */
                    if (d < 4u) {
                        uint16_t f4 = (uint16_t)(c->flags & 0xF0u);
                        c->r[d] = (uint16_t)((f4 << 8) | f4);
                    }
                    cyc = 6u;
                    break;
                case 7u: /* RSWD */
                    c->flags = (uint8_t)(c->r[d] & 0xF0u); cyc = 6u; break;
            }
        } else if (op < 0x0080u) {
            /* Shifts & Rotates on R0..R3 (non-interruptible) */
            c->non_int = 1u;
#ifdef UN_COPROC_CPU_XTENSA_ASM
            cyc = un_asm_cp16_shift(c, op);
#else
            uint8_t d = (uint8_t)(op & 3u);
            uint8_t m2 = (uint8_t)((op >> 2) & 1u); /* 0 => 1-bit, 1 => 2-bit */
            uint8_t sub = (uint8_t)((op >> 3) & 7u);
            uint16_t v = c->r[d];
            cyc = m2 ? 8u : 6u;
            switch (sub) {
                case 0u: /* SWAP */
                    if (!m2) v = (uint16_t)(((v & 0x00FFu) << 8) | ((v >> 8) & 0x00FFu));
                    else     v = (uint16_t)(((v & 0x00FFu) << 8) | (v & 0x00FFu));
                    c->r[d] = v;
                    c->flags = (uint8_t)((c->flags & ~(CP16_S | CP16_Z)) |
                                         ((v & 0x0080u) ? CP16_S : 0u) |
                                         ((v == 0u) ? CP16_Z : 0u));
                    break;
                case 1u: /* SLL */
                    v = (uint16_t)(v << (m2 ? 2u : 1u));
                    c->r[d] = v; cp16_set_sz(c, v);
                    break;
                case 2u: /* RLC */ {
                    uint8_t old_c = (c->flags & CP16_C) ? 1u : 0u;
                    uint8_t old_o = (c->flags & CP16_O) ? 1u : 0u;
                    if (!m2) {
                        uint8_t nc = (uint8_t)((v >> 15) & 1u);
                        v = (uint16_t)((v << 1) | old_c);
                        c->flags = (uint8_t)((c->flags & ~CP16_C) | (nc ? CP16_C : 0u));
                    } else {
                        uint8_t nc = (uint8_t)((v >> 15) & 1u);
                        uint8_t no = (uint8_t)((v >> 14) & 1u);
                        v = (uint16_t)((v << 2) | (old_c << 1) | old_o);
                        c->flags = (uint8_t)((c->flags & ~(CP16_C | CP16_O)) |
                                             (nc ? CP16_C : 0u) | (no ? CP16_O : 0u));
                    }
                    c->r[d] = v; cp16_set_sz(c, v);
                    break;
                }
                case 3u: /* SLLC */ {
                    if (!m2) {
                        uint8_t nc = (uint8_t)((v >> 15) & 1u);
                        v = (uint16_t)(v << 1);
                        c->flags = (uint8_t)((c->flags & ~CP16_C) | (nc ? CP16_C : 0u));
                    } else {
                        uint8_t nc = (uint8_t)((v >> 15) & 1u);
                        uint8_t no = (uint8_t)((v >> 14) & 1u);
                        v = (uint16_t)(v << 2);
                        c->flags = (uint8_t)((c->flags & ~(CP16_C | CP16_O)) |
                                             (nc ? CP16_C : 0u) | (no ? CP16_O : 0u));
                    }
                    c->r[d] = v; cp16_set_sz(c, v);
                    break;
                }
                case 4u: /* SLR */
                    v = (uint16_t)(v >> (m2 ? 2u : 1u));
                    c->r[d] = v;
                    c->flags = (uint8_t)((c->flags & ~(CP16_S | CP16_Z)) |
                                         ((v & 0x0080u) ? CP16_S : 0u) |
                                         ((v == 0u) ? CP16_Z : 0u));
                    break;
                case 5u: /* SAR */ {
                    int16_t sv = (int16_t)v;
                    v = (uint16_t)(sv >> (m2 ? 2 : 1));
                    c->r[d] = v;
                    c->flags = (uint8_t)((c->flags & ~(CP16_S | CP16_Z)) |
                                         ((v & 0x0080u) ? CP16_S : 0u) |
                                         ((v == 0u) ? CP16_Z : 0u));
                    break;
                }
                case 6u: /* RRC */ {
                    uint8_t old_c = (c->flags & CP16_C) ? 1u : 0u;
                    uint8_t old_o = (c->flags & CP16_O) ? 1u : 0u;
                    if (!m2) {
                        uint8_t nc = (uint8_t)(v & 1u);
                        v = (uint16_t)((v >> 1) | ((uint16_t)old_c << 15));
                        c->flags = (uint8_t)((c->flags & ~CP16_C) | (nc ? CP16_C : 0u));
                    } else {
                        uint8_t nc = (uint8_t)(v & 1u);
                        uint8_t no = (uint8_t)((v >> 1) & 1u);
                        v = (uint16_t)((v >> 2) | ((uint16_t)old_o << 15) | ((uint16_t)old_c << 14));
                        c->flags = (uint8_t)((c->flags & ~(CP16_C | CP16_O)) |
                                             (nc ? CP16_C : 0u) | (no ? CP16_O : 0u));
                    }
                    c->r[d] = v;
                    c->flags = (uint8_t)((c->flags & ~(CP16_S | CP16_Z)) |
                                         ((v & 0x0080u) ? CP16_S : 0u) |
                                         ((v == 0u) ? CP16_Z : 0u));
                    break;
                }
                case 7u: /* SARC */ {
                    int16_t sv = (int16_t)v;
                    if (!m2) {
                        uint8_t nc = (uint8_t)(v & 1u);
                        v = (uint16_t)(sv >> 1);
                        c->flags = (uint8_t)((c->flags & ~CP16_C) | (nc ? CP16_C : 0u));
                    } else {
                        uint8_t nc = (uint8_t)(v & 1u);
                        uint8_t no = (uint8_t)((v >> 1) & 1u);
                        v = (uint16_t)(sv >> 2);
                        c->flags = (uint8_t)((c->flags & ~(CP16_C | CP16_O)) |
                                             (nc ? CP16_C : 0u) | (no ? CP16_O : 0u));
                    }
                    c->r[d] = v;
                    c->flags = (uint8_t)((c->flags & ~(CP16_S | CP16_Z)) |
                                         ((v & 0x0080u) ? CP16_S : 0u) |
                                         ((v == 0u) ? CP16_Z : 0u));
                    break;
                }
            }
#endif
        } else if (op < 0x0200u) {
            /* Register-to-Register: MOVR, ADDR, SUBR, CMPR, ANDR, XORR */
            uint8_t grp = (uint8_t)((op >> 6) & 7u);
            uint8_t s = (uint8_t)((op >> 3) & 7u);
            uint8_t d = (uint8_t)(op & 7u);
            uint16_t sv = c->r[s];
            cyc = (d == 7u) ? 7u : 6u;
            switch (grp) {
                case 2u: /* MOVR */
                    c->r[d] = sv; cp16_set_sz(c, sv); break;
                case 3u: /* ADDR */
                    c->r[d] = cp16_add(c, c->r[d], sv); break;
                case 4u: /* SUBR */
                    c->r[d] = cp16_sub(c, c->r[d], sv); break;
                case 5u: /* CMPR */
                    (void)cp16_sub(c, c->r[d], sv); break;
                case 6u: /* ANDR */
                    c->r[d] &= sv; cp16_set_sz(c, c->r[d]); break;
                case 7u: /* XORR */
                    c->r[d] ^= sv; cp16_set_sz(c, c->r[d]); break;
            }
        } else if (op < 0x0240u) {
            /* Conditional Branches: 1000 00 d e cccc */
            uint16_t disp = cp16_rd16(b, c->r[7]++);
            uint8_t back = (uint8_t)((op >> 5) & 1u);
            uint8_t ext_b = (uint8_t)((op >> 4) & 1u);
            uint8_t cc = (uint8_t)(op & 0x0Fu);
            int taken = 0;
            if (!ext_b) {
#ifdef UN_COPROC_CPU_XTENSA_ASM
                taken = un_asm_cp16_cond(c->flags, cc);
#else
                uint8_t S = (c->flags & CP16_S) ? 1u : 0u;
                uint8_t Z = (c->flags & CP16_Z) ? 1u : 0u;
                uint8_t O = (c->flags & CP16_O) ? 1u : 0u;
                uint8_t C = (c->flags & CP16_C) ? 1u : 0u;
                switch (cc & 7u) {
                    case 0u: taken = 1; break;
                    case 1u: taken = C; break;
                    case 2u: taken = O; break;
                    case 3u: taken = !S; break;
                    case 4u: taken = Z; break;
                    case 5u: taken = (S != O); break;
                    case 6u: taken = (Z || (S != O)); break;
                    case 7u: taken = (S != C); break;
                }
                if (cc & 8u) taken = !taken;
#endif
            }
            if (taken) {
                c->r[7] = back ? (uint16_t)(c->r[7] - 1u - disp) : (uint16_t)(c->r[7] + disp);
                cyc = 9u;
            } else {
                cyc = 7u;
            }
        } else {
            /* Direct / Indirect / Immediate memory ops: 1001..1111 mmm ddd */
            uint8_t grp = (uint8_t)((op >> 6) & 7u);
            uint8_t mmm = (uint8_t)((op >> 3) & 7u);
            uint8_t d   = (uint8_t)(op & 7u);
            if (grp == 1u) {
                /* MVO / MVO@ / MVOI (no flags modified) */
                c->non_int = 1u;
                uint16_t addr;
                if (mmm == 0u) { addr = cp16_rd16(b, c->r[7]++); cyc = 11u; }
                else if (mmm <= 3u) { addr = c->r[mmm]; cyc = 9u; }
                else if (mmm <= 6u) { addr = c->r[mmm]++; cyc = 9u; } /* R4/R5/R6 post-inc! */
                else { addr = c->r[7]++; cyc = 9u; }
                cp16_wr16(b, addr, c->r[d]);
            } else {
                /* MVI, ADD, SUB, CMP, AND, XOR */
                uint16_t val;
                if (mmm == 0u) {
                    uint16_t addr = cp16_rd16(b, c->r[7]++);
                    val = cp16_rd16(b, addr);
                    cyc = 10u;
                } else if (mmm == 6u) {
                    uint16_t addr = --c->r[6];
                    val = cp16_rd16(b, addr);
                    cyc = 11u;
                } else if (was_sdbd) {
                    uint16_t lo, hi;
                    if (mmm <= 3u) {
                        uint16_t a = c->r[mmm];
                        lo = cp16_rd16(b, a);
                        hi = cp16_rd16(b, (uint16_t)(a + 1u));
                    } else {
                        lo = cp16_rd16(b, c->r[mmm]++);
                        hi = cp16_rd16(b, c->r[mmm]++);
                    }
                    val = (uint16_t)((lo & 0x00FFu) | ((hi & 0x00FFu) << 8));
                    cyc = 10u;
                } else if (mmm <= 3u) {
                    val = cp16_rd16(b, c->r[mmm]);
                    cyc = 8u;
                } else {
                    val = cp16_rd16(b, c->r[mmm]++);
                    cyc = 8u;
                }
                if (d == 7u) cyc += 1u;
                switch (grp) {
                    case 2u: /* MVI (does NOT affect flags!) */
                        c->r[d] = val; break;
                    case 3u: /* ADD */
                        c->r[d] = cp16_add(c, c->r[d], val); break;
                    case 4u: /* SUB */
                        c->r[d] = cp16_sub(c, c->r[d], val); break;
                    case 5u: /* CMP */
                        (void)cp16_sub(c, c->r[d], val); break;
                    case 6u: /* AND */
                        c->r[d] &= val; cp16_set_sz(c, c->r[d]); break;
                    case 7u: /* XOR */
                        c->r[d] ^= val; cp16_set_sz(c, c->r[d]); break;
                }
            }
        }

        used += cyc;
        if (ext) {
            ext->total_cycles += cyc;
            if (ext->io_fast_fwd_until) {
                uint32_t target = ext->io_fast_fwd_until;
                ext->io_fast_fwd_until = 0u;
                if (target > ext->total_cycles && used < budget) {
                    uint32_t skip = target - ext->total_cycles;
                    if (skip > budget - used) skip = budget - used;
                    used += skip;
                    ext->total_cycles += skip;
                }
            }
            if (ext->stop_reason) break;
        }
    }
    return used;
}

/* =========================================================================
 * Generic Motorola 6809 8/16-bit CPU Core (COPROC_CPU_6809)
 * ========================================================================= */
#define M6809_CC_C  0x01u
#define M6809_CC_V  0x02u
#define M6809_CC_Z  0x04u
#define M6809_CC_N  0x08u
#define M6809_CC_I  0x10u
#define M6809_CC_H  0x20u
#define M6809_CC_F  0x40u
#define M6809_CC_E  0x80u

static inline uint16_t m09_get_d(const coproc_6809_t *c) {
    return (uint16_t)(((uint16_t)c->a << 8) | c->b);
}
static inline void m09_set_d(coproc_6809_t *c, uint16_t v) {
    c->a = (uint8_t)(v >> 8);
    c->b = (uint8_t)(v & 0xFFu);
}
static inline uint8_t m09_rd8(coproc_cpu_bus_t *b, uint16_t a) {
    return mem_rd(b, a);
}
static inline void m09_wr8(coproc_cpu_bus_t *b, uint16_t a, uint8_t v) {
    mem_wr(b, a, v);
}
static inline uint16_t m09_rd16(coproc_cpu_bus_t *b, uint16_t a) {
    uint16_t hi = m09_rd8(b, a);
    uint16_t lo = m09_rd8(b, (uint16_t)(a + 1u));
    return (uint16_t)((hi << 8) | lo);
}
static inline void m09_wr16(coproc_cpu_bus_t *b, uint16_t a, uint16_t v) {
    m09_wr8(b, a, (uint8_t)(v >> 8));
    m09_wr8(b, (uint16_t)(a + 1u), (uint8_t)(v & 0xFFu));
}
static inline uint8_t m09_f8(coproc_6809_t *c, coproc_cpu_bus_t *b) {
    return m09_rd8(b, c->pc++);
}
static inline uint16_t m09_f16(coproc_6809_t *c, coproc_cpu_bus_t *b) {
    uint16_t hi = m09_rd8(b, c->pc++);
    uint16_t lo = m09_rd8(b, c->pc++);
    return (uint16_t)((hi << 8) | lo);
}
static inline void m09_push8(coproc_cpu_bus_t *b, uint16_t *sp, uint8_t v) {
    (*sp)--;
    m09_wr8(b, *sp, v);
}
static inline void m09_push16(coproc_cpu_bus_t *b, uint16_t *sp, uint16_t v) {
    m09_push8(b, sp, (uint8_t)(v & 0xFFu));
    m09_push8(b, sp, (uint8_t)(v >> 8));
}
static inline uint8_t m09_pull8(coproc_cpu_bus_t *b, uint16_t *sp) {
    uint8_t v = m09_rd8(b, *sp);
    (*sp)++;
    return v;
}
static inline uint16_t m09_pull16(coproc_cpu_bus_t *b, uint16_t *sp) {
    uint16_t hi = m09_pull8(b, sp);
    uint16_t lo = m09_pull8(b, sp);
    return (uint16_t)((hi << 8) | lo);
}
static inline void m09_nzv0_8(coproc_6809_t *c, uint8_t v) {
    c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V))
            | ((v & 0x80u) ? M6809_CC_N : 0u)
            | (v == 0u ? M6809_CC_Z : 0u));
}
static inline void m09_nzv0_16(coproc_6809_t *c, uint16_t v) {
    c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V))
            | ((v & 0x8000u) ? M6809_CC_N : 0u)
            | (v == 0u ? M6809_CC_Z : 0u));
}
#ifdef UN_COPROC_CPU_XTENSA_ASM
#define m09_add8 un_asm_m09_add8
#define m09_sub8 un_asm_m09_sub8
#define m09_add16(c_, a_, b_) un_asm_m09_addsub16((c_), (a_), (b_), 0u)
#define m09_sub16(c_, a_, b_) un_asm_m09_addsub16((c_), (a_), (b_), 1u)
#define m09_cond un_asm_m09_cond
#else
static inline uint8_t m09_add8(coproc_6809_t *c, uint8_t a, uint8_t b, uint8_t cin) {
    uint16_t r = (uint16_t)a + b + cin;
    uint8_t res = (uint8_t)r;
    uint8_t cc = (uint8_t)(c->cc & ~(M6809_CC_H | M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C));
    if (((a & 0x0Fu) + (b & 0x0Fu) + cin) & 0x10u) cc |= M6809_CC_H;
    if (res & 0x80u) cc |= M6809_CC_N;
    if (res == 0u) cc |= M6809_CC_Z;
    if (((a ^ res) & (b ^ res)) & 0x80u) cc |= M6809_CC_V;
    if (r & 0x100u) cc |= M6809_CC_C;
    c->cc = cc;
    return res;
}
static inline uint8_t m09_sub8(coproc_6809_t *c, uint8_t a, uint8_t b, uint8_t cin) {
    uint16_t r = (uint16_t)a - b - cin;
    uint8_t res = (uint8_t)r;
    uint8_t cc = (uint8_t)(c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C));
    if (res & 0x80u) cc |= M6809_CC_N;
    if (res == 0u) cc |= M6809_CC_Z;
    if (((a ^ b) & (a ^ res)) & 0x80u) cc |= M6809_CC_V;
    if (r & 0x100u) cc |= M6809_CC_C;
    c->cc = cc;
    return res;
}
static inline uint16_t m09_add16(coproc_6809_t *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + b;
    uint16_t res = (uint16_t)r;
    uint8_t cc = (uint8_t)(c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C));
    if (res & 0x8000u) cc |= M6809_CC_N;
    if (res == 0u) cc |= M6809_CC_Z;
    if (((a ^ res) & (b ^ res)) & 0x8000u) cc |= M6809_CC_V;
    if (r & 0x10000u) cc |= M6809_CC_C;
    c->cc = cc;
    return res;
}
static inline uint16_t m09_sub16(coproc_6809_t *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a - b;
    uint16_t res = (uint16_t)r;
    uint8_t cc = (uint8_t)(c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C));
    if (res & 0x8000u) cc |= M6809_CC_N;
    if (res == 0u) cc |= M6809_CC_Z;
    if (((a ^ b) & (a ^ res)) & 0x8000u) cc |= M6809_CC_V;
    if (r & 0x10000u) cc |= M6809_CC_C;
    c->cc = cc;
    return res;
}
static inline int m09_cond(uint8_t cc, uint8_t code) {
    int n = (cc & M6809_CC_N) != 0u;
    int z = (cc & M6809_CC_Z) != 0u;
    int v = (cc & M6809_CC_V) != 0u;
    int c = (cc & M6809_CC_C) != 0u;
    switch (code & 0x0Fu) {
        case 0x0: return 1;
        case 0x1: return 0;
        case 0x2: return !c && !z;
        case 0x3: return c || z;
        case 0x4: return !c;
        case 0x5: return c;
        case 0x6: return !z;
        case 0x7: return z;
        case 0x8: return !v;
        case 0x9: return v;
        case 0xA: return !n;
        case 0xB: return n;
        case 0xC: return n == v;
        case 0xD: return n != v;
        case 0xE: return !z && (n == v);
        default:  return z || (n != v);
    }
}
#endif
static uint16_t *m09_idx_reg(coproc_6809_t *c, uint8_t pb) {
    switch ((pb >> 5) & 3u) {
        case 0: return &c->x;
        case 1: return &c->y;
        case 2: return &c->u;
        default: return &c->s;
    }
}
static uint16_t m09_ea_idx(coproc_6809_t *c, coproc_cpu_bus_t *b, uint32_t *extra_cyc) {
    uint8_t pb = m09_f8(c, b);
    uint16_t *rp = m09_idx_reg(c, pb);
    if ((pb & 0x80u) == 0u) {
        int16_t off = (pb & 0x10u) ? (int16_t)(pb | 0xFFE0u) : (int16_t)(pb & 0x1Fu);
        *extra_cyc = 1u;
        return (uint16_t)(*rp + (uint16_t)off);
    }
    uint8_t ind = (pb & 0x10u) != 0u;
    uint16_t ea = 0u;
    uint32_t ec = 0u;
    switch (pb & 0x0Fu) {
        case 0x0: ea = *rp; (*rp)++; ec = 2u; break;
        case 0x1: ea = *rp; *rp = (uint16_t)(*rp + 2u); ec = 3u; break;
        case 0x2: (*rp)--; ea = *rp; ec = 2u; break;
        case 0x3: *rp = (uint16_t)(*rp - 2u); ea = *rp; ec = 3u; break;
        case 0x4: ea = *rp; ec = 0u; break;
        case 0x5: ea = (uint16_t)(*rp + (uint16_t)(int16_t)(int8_t)c->b); ec = 1u; break;
        case 0x6: ea = (uint16_t)(*rp + (uint16_t)(int16_t)(int8_t)c->a); ec = 1u; break;
        case 0x8: { int8_t o = (int8_t)m09_f8(c, b); ea = (uint16_t)(*rp + (uint16_t)(int16_t)o); ec = 1u; break; }
        case 0x9: { uint16_t o = m09_f16(c, b); ea = (uint16_t)(*rp + o); ec = 4u; break; }
        case 0xB: ea = (uint16_t)(*rp + m09_get_d(c)); ec = 4u; break;
        case 0xC: { int8_t o = (int8_t)m09_f8(c, b); ea = (uint16_t)(c->pc + (uint16_t)(int16_t)o); ec = 1u; break; }
        case 0xD: { uint16_t o = m09_f16(c, b); ea = (uint16_t)(c->pc + o); ec = 5u; break; }
        case 0xF: ea = m09_f16(c, b); ec = 2u; break;
        default:  ea = *rp; ec = 0u; break;
    }
    if (ind) {
        ea = m09_rd16(b, ea);
        ec += 3u;
    }
    *extra_cyc = ec;
    return ea;
}
#ifdef UN_COPROC_CPU_XTENSA_ASM
#define m09_tfr_get un_asm_m09_tfr_get
#define m09_tfr_set un_asm_m09_tfr_set
#else
static uint16_t m09_tfr_get(const coproc_6809_t *c, uint8_t code) {
    switch (code & 0x0Fu) {
        case 0x0: return m09_get_d(c);
        case 0x1: return c->x;
        case 0x2: return c->y;
        case 0x3: return c->u;
        case 0x4: return c->s;
        case 0x5: return c->pc;
        case 0x8: return (uint16_t)(0xFF00u | c->a);
        case 0x9: return (uint16_t)(0xFF00u | c->b);
        case 0xA: return (uint16_t)(0xFF00u | c->cc);
        case 0xB: return (uint16_t)(0xFF00u | c->dp);
        default:  return 0xFFFFu;
    }
}
static void m09_tfr_set(coproc_6809_t *c, uint8_t code, uint16_t v) {
    switch (code & 0x0Fu) {
        case 0x0: m09_set_d(c, v); break;
        case 0x1: c->x = v; break;
        case 0x2: c->y = v; break;
        case 0x3: c->u = v; break;
        case 0x4: c->s = v; c->nmi_armed = 1u; break;
        case 0x5: c->pc = v; break;
        case 0x8: c->a = (uint8_t)v; break;
        case 0x9: c->b = (uint8_t)v; break;
        case 0xA: c->cc = (uint8_t)v; break;
        case 0xB: c->dp = (uint8_t)v; break;
        default:  break;
    }
}
#endif
static uint32_t m09_push_mask(coproc_6809_t *c, coproc_cpu_bus_t *b, uint16_t *sp, uint8_t mask, int is_u) {
    uint32_t cyc = 5u;
    if (mask & 0x80u) { m09_push16(b, sp, c->pc); cyc += 2u; }
    if (mask & 0x40u) { m09_push16(b, sp, is_u ? c->s : c->u); cyc += 2u; }
    if (mask & 0x20u) { m09_push16(b, sp, c->y); cyc += 2u; }
    if (mask & 0x10u) { m09_push16(b, sp, c->x); cyc += 2u; }
    if (mask & 0x08u) { m09_push8(b, sp, c->dp); cyc += 1u; }
    if (mask & 0x04u) { m09_push8(b, sp, c->b); cyc += 1u; }
    if (mask & 0x02u) { m09_push8(b, sp, c->a); cyc += 1u; }
    if (mask & 0x01u) { m09_push8(b, sp, c->cc); cyc += 1u; }
    return cyc;
}
static uint32_t m09_pull_mask(coproc_6809_t *c, coproc_cpu_bus_t *b, uint16_t *sp, uint8_t mask, int is_u) {
    uint32_t cyc = 5u;
    if (mask & 0x01u) { c->cc = m09_pull8(b, sp); cyc += 1u; }
    if (mask & 0x02u) { c->a = m09_pull8(b, sp); cyc += 1u; }
    if (mask & 0x04u) { c->b = m09_pull8(b, sp); cyc += 1u; }
    if (mask & 0x08u) { c->dp = m09_pull8(b, sp); cyc += 1u; }
    if (mask & 0x10u) { c->x = m09_pull16(b, sp); cyc += 2u; }
    if (mask & 0x20u) { c->y = m09_pull16(b, sp); cyc += 2u; }
    if (mask & 0x40u) {
        uint16_t v = m09_pull16(b, sp);
        if (is_u) { c->s = v; c->nmi_armed = 1u; } else { c->u = v; }
        cyc += 2u;
    }
    if (mask & 0x80u) { c->pc = m09_pull16(b, sp); cyc += 2u; }
    return cyc;
}
#ifdef UN_COPROC_CPU_XTENSA_ASM
#define m09_unary un_asm_m09_unary
#else
static uint8_t m09_unary(coproc_6809_t *c, uint8_t low, uint8_t v, int *write_back) {
    *write_back = 1;
    switch (low) {
        case 0x0: { /* NEG */
            uint8_t r = (uint8_t)(0u - v);
            uint8_t cc = (uint8_t)(c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C));
            if (r & 0x80u) cc |= M6809_CC_N;
            if (r == 0u) cc |= M6809_CC_Z;
            if (v == 0x80u) cc |= M6809_CC_V;
            if (v != 0u) cc |= M6809_CC_C;
            c->cc = cc;
            return r;
        }
        case 0x3: { /* COM */
            uint8_t r = (uint8_t)~v;
            m09_nzv0_8(c, r);
            c->cc |= M6809_CC_C;
            return r;
        }
        case 0x4: { /* LSR */
            uint8_t r = (uint8_t)(v >> 1);
            c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_C))
                    | (r == 0u ? M6809_CC_Z : 0u) | ((v & 1u) ? M6809_CC_C : 0u));
            return r;
        }
        case 0x6: { /* ROR */
            uint8_t ci = (c->cc & M6809_CC_C) ? 0x80u : 0u;
            uint8_t r = (uint8_t)((v >> 1) | ci);
            c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_C))
                    | ((r & 0x80u) ? M6809_CC_N : 0u) | (r == 0u ? M6809_CC_Z : 0u)
                    | ((v & 1u) ? M6809_CC_C : 0u));
            return r;
        }
        case 0x7: { /* ASR */
            uint8_t r = (uint8_t)((v >> 1) | (v & 0x80u));
            c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_C))
                    | ((r & 0x80u) ? M6809_CC_N : 0u) | (r == 0u ? M6809_CC_Z : 0u)
                    | ((v & 1u) ? M6809_CC_C : 0u));
            return r;
        }
        case 0x8: { /* ASL / LSL */
            uint8_t r = (uint8_t)(v << 1);
            uint8_t cc = (uint8_t)(c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C));
            if (r & 0x80u) cc |= M6809_CC_N;
            if (r == 0u) cc |= M6809_CC_Z;
            if (((v ^ (uint8_t)(v << 1)) & 0x80u) != 0u) cc |= M6809_CC_V;
            if (v & 0x80u) cc |= M6809_CC_C;
            c->cc = cc;
            return r;
        }
        case 0x9: { /* ROL */
            uint8_t ci = (c->cc & M6809_CC_C) ? 1u : 0u;
            uint8_t r = (uint8_t)((v << 1) | ci);
            uint8_t cc = (uint8_t)(c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V | M6809_CC_C));
            if (r & 0x80u) cc |= M6809_CC_N;
            if (r == 0u) cc |= M6809_CC_Z;
            if (((v ^ r) & 0x80u) != 0u) cc |= M6809_CC_V;
            if (v & 0x80u) cc |= M6809_CC_C;
            c->cc = cc;
            return r;
        }
        case 0xA: { /* DEC */
            uint8_t r = (uint8_t)(v - 1u);
            c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V))
                    | ((r & 0x80u) ? M6809_CC_N : 0u) | (r == 0u ? M6809_CC_Z : 0u)
                    | (v == 0x80u ? M6809_CC_V : 0u));
            return r;
        }
        case 0xC: { /* INC */
            uint8_t r = (uint8_t)(v + 1u);
            c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z | M6809_CC_V))
                    | ((r & 0x80u) ? M6809_CC_N : 0u) | (r == 0u ? M6809_CC_Z : 0u)
                    | (v == 0x7Fu ? M6809_CC_V : 0u));
            return r;
        }
        case 0xD: { /* TST */
            *write_back = 0;
            m09_nzv0_8(c, v);
            return v;
        }
        case 0xF: { /* CLR */
            c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_V | M6809_CC_C)) | M6809_CC_Z);
            return 0u;
        }
        default:
            *write_back = 0;
            return v;
    }
}
#endif
static void m09_enter_int(coproc_6809_t *c, coproc_cpu_bus_t *b, uint16_t vec, int fast, uint8_t mask_set) {
    if (c->halted != 1u) {
        if (fast) {
            c->cc &= (uint8_t)~M6809_CC_E;
            m09_push16(b, &c->s, c->pc);
            m09_push8(b, &c->s, c->cc);
        } else {
            c->cc |= M6809_CC_E;
            (void)m09_push_mask(c, b, &c->s, 0xFFu, 0);
        }
    }
    c->halted = 0u;
    c->cc |= mask_set;
    c->pc = m09_rd16(b, vec);
}

void coproc_6809_reset(coproc_6809_t *c, coproc_cpu_bus_t *bus,
                       uint16_t init_pc, uint16_t init_sp) {
    memset(c, 0, sizeof(*c));
    c->cc = (uint8_t)(M6809_CC_I | M6809_CC_F);
    c->s = init_sp;
    if (init_sp != 0u) c->nmi_armed = 1u;
    if (init_pc == 0xFFFFu && bus) {
        c->pc = m09_rd16(bus, 0xFFFEu);
    } else {
        c->pc = init_pc;
    }
}

uint32_t coproc_6809_step(coproc_6809_t *c, coproc_cpu_bus_t *b, uint32_t budget) {
    uint32_t used = 0u;
    coproc_cpu_ext_t *ext = b->ext;
    bus_prepare_fast(b);
    const int can_snap = (b->pager && b->pager->mode != COPROC_PAGER_OFF) ||
                         (ext && ext->io_mode == COPROC_IO_HOOK_TRAP);
    coproc_6809_t snap = *c;
    while (used < budget) {
        if (ext && ext->io_mode == COPROC_IO_HOOK_VM && ext->io_next_event != 0u &&
            ext->total_cycles >= ext->io_next_event) {
            ext->io_next_event = 0u;
            (void)io_hook_run_vm(ext, 0u, 0u, 2u);
            if (ext->stop_reason) break;
        }
        if (ext && ext->io_nmi_edge) {
            ext->io_nmi_edge = 0u;
            if (c->nmi_armed) c->nmi_pending = 1u;
        }
        uint8_t irq_active = (c->irq_line || (ext && ext->io_irq_level)) ? 1u : 0u;
        if (c->nmi_pending) {
            c->nmi_pending = 0u;
            m09_enter_int(c, b, 0xFFFCu, 0, (uint8_t)(M6809_CC_I | M6809_CC_F));
            used += 19u;
            if (ext) ext->total_cycles += 19u;
            continue;
        }
        uint8_t firq_active = (c->firq_line || (ext && ext->io_firq_level)) ? 1u : 0u;
        if (firq_active) {
            if (c->halted == 2u) c->halted = 0u;
            if (!(c->cc & M6809_CC_F)) {
                m09_enter_int(c, b, 0xFFF6u, 1, (uint8_t)(M6809_CC_I | M6809_CC_F));
                used += 10u;
                if (ext) ext->total_cycles += 10u;
                continue;
            }
        }
        if (irq_active) {
            if (c->halted == 2u) c->halted = 0u;
            if (!(c->cc & M6809_CC_I)) {
                m09_enter_int(c, b, 0xFFF8u, 0, M6809_CC_I);
                used += 19u;
                if (ext) ext->total_cycles += 19u;
                continue;
            }
        }
        if (c->halted) {
            uint32_t adv = budget - used;
            if (ext && ext->io_next_event != 0u && ext->io_next_event > ext->total_cycles) {
                uint32_t to_ev = ext->io_next_event - ext->total_cycles;
                if (to_ev < adv) adv = to_ev;
            }
            if (adv == 0u) adv = 1u;
            used += adv;
            if (ext) ext->total_cycles += adv;
            continue;
        }
        if (ext && ext->bp_count) {
            if (ext->bp_skip_once) {
                ext->bp_skip_once = 0u;
            } else {
                int hit = 0;
                for (uint8_t bi = 0; bi < ext->bp_count; bi++) {
                    if (ext->bp_pc[bi] == c->pc) { hit = 1; break; }
                }
                if (hit) {
                    ext->stop_reason = COPROC_CPU_STATUS_BREAKPOINT;
                    ext->trap_addr = c->pc;
                    ext->bp_skip_once = 1u;
                    break;
                }
            }
        }

        if (can_snap) snap = *c;
        uint8_t op = m09_f8(c, b);
        uint32_t cyc = 2u;

        if (op == 0x10u) {
            /* Page 2 (0x10 xx) */
            uint8_t op2 = m09_f8(c, b);
            if (op2 >= 0x21u && op2 <= 0x2Fu) {
                int16_t off = (int16_t)m09_f16(c, b);
                if (m09_cond(c->cc, (uint8_t)(op2 & 0x0Fu))) {
                    c->pc = (uint16_t)(c->pc + (uint16_t)off);
                    cyc = 6u;
                } else {
                    cyc = 5u;
                }
            } else if (op2 == 0x3Fu) {
                /* SWI2 */
                m09_enter_int(c, b, 0xFFF4u, 0, 0u);
                cyc = 20u;
            } else {
                uint8_t mode = (uint8_t)((op2 >> 4) & 3u); /* 0=imm,1=dir,2=idx,3=ext */
                uint8_t lo = (uint8_t)(op2 & 0x0Fu);
                uint16_t ea = 0u;
                uint32_t ec = 0u;
                if (mode == 1u) { ea = (uint16_t)(((uint16_t)c->dp << 8) | m09_f8(c, b)); cyc = 6u; }
                else if (mode == 2u) { ea = m09_ea_idx(c, b, &ec); cyc = 6u + ec; }
                else if (mode == 3u) { ea = m09_f16(c, b); cyc = 7u; }
                else { cyc = 5u; }

                if (op2 >= 0x80u && op2 <= 0xBFu) {
                    if (lo == 0x3u) { /* CMPD */
                        uint16_t v = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                        (void)m09_sub16(c, m09_get_d(c), v);
                        cyc += 1u;
                    } else if (lo == 0xCu) { /* CMPY */
                        uint16_t v = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                        (void)m09_sub16(c, c->y, v);
                        cyc += 1u;
                    } else if (lo == 0xEu) { /* LDY */
                        c->y = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                        m09_nzv0_16(c, c->y);
                    } else if (lo == 0xFu && mode != 0u) { /* STY */
                        m09_wr16(b, ea, c->y);
                        m09_nzv0_16(c, c->y);
                    }
                } else if (op2 >= 0xC0u) {
                    if (lo == 0xEu) { /* LDS */
                        c->s = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                        c->nmi_armed = 1u;
                        m09_nzv0_16(c, c->s);
                    } else if (lo == 0xFu && mode != 0u) { /* STS */
                        m09_wr16(b, ea, c->s);
                        m09_nzv0_16(c, c->s);
                    }
                }
            }
        } else if (op == 0x11u) {
            /* Page 3 (0x11 xx) */
            uint8_t op2 = m09_f8(c, b);
            if (op2 == 0x3Fu) {
                /* SWI3 */
                m09_enter_int(c, b, 0xFFF2u, 0, 0u);
                cyc = 20u;
            } else {
                uint8_t mode = (uint8_t)((op2 >> 4) & 3u);
                uint8_t lo = (uint8_t)(op2 & 0x0Fu);
                uint16_t ea = 0u;
                uint32_t ec = 0u;
                if (mode == 1u) { ea = (uint16_t)(((uint16_t)c->dp << 8) | m09_f8(c, b)); cyc = 7u; }
                else if (mode == 2u) { ea = m09_ea_idx(c, b, &ec); cyc = 7u + ec; }
                else if (mode == 3u) { ea = m09_f16(c, b); cyc = 8u; }
                else { cyc = 5u; }
                if (lo == 0x3u) { /* CMPU */
                    uint16_t v = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                    (void)m09_sub16(c, c->u, v);
                } else if (lo == 0xCu) { /* CMPS */
                    uint16_t v = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                    (void)m09_sub16(c, c->s, v);
                }
            }
        } else if (op < 0x10u || (op >= 0x60u && op < 0x80u)) {
            /* Unary memory ops: Direct (0x00..0x0F), Indexed (0x60..0x6F), Extended (0x70..0x7F) */
            uint8_t lo = (uint8_t)(op & 0x0Fu);
            uint16_t ea;
            uint32_t ec = 0u;
            if (op < 0x10u) {
                ea = (uint16_t)(((uint16_t)c->dp << 8) | m09_f8(c, b));
                cyc = (lo == 0xEu) ? 3u : 6u;
            } else if (op < 0x70u) {
                ea = m09_ea_idx(c, b, &ec);
                cyc = ((lo == 0xEu) ? 3u : 6u) + ec;
            } else {
                ea = m09_f16(c, b);
                cyc = (lo == 0xEu) ? 4u : 7u;
            }
            if (lo == 0xEu) { /* JMP */
                c->pc = ea;
            } else {
                uint8_t v = (lo == 0xFu) ? 0u : m09_rd8(b, ea);
                int wb = 0;
                uint8_t r = m09_unary(c, lo, v, &wb);
                if (wb) m09_wr8(b, ea, r);
            }
        } else if (op >= 0x40u && op < 0x60u) {
            /* Unary accumulator ops: A (0x40..0x4F), B (0x50..0x5F) */
            int wb = 0;
            uint8_t *rp = (op < 0x50u) ? &c->a : &c->b;
            uint8_t r = m09_unary(c, (uint8_t)(op & 0x0Fu), *rp, &wb);
            if (wb) *rp = r;
            cyc = 2u;
        } else if (op >= 0x20u && op < 0x30u) {
            /* Short relative branches */
            int8_t off = (int8_t)m09_f8(c, b);
            if (m09_cond(c->cc, (uint8_t)(op & 0x0Fu))) {
                c->pc = (uint16_t)(c->pc + (uint16_t)(int16_t)off);
            }
            cyc = 3u;
        } else if (op >= 0x12u && op < 0x40u) {
            /* Inherent / Stack / LEA / Misc */
            switch (op) {
                case 0x12u: cyc = 2u; break; /* NOP */
                case 0x13u: c->halted = 2u; cyc = 4u; break; /* SYNC */
                case 0x16u: { int16_t off = (int16_t)m09_f16(c, b); c->pc = (uint16_t)(c->pc + (uint16_t)off); cyc = 5u; break; } /* LBRA */
                case 0x17u: { int16_t off = (int16_t)m09_f16(c, b); m09_push16(b, &c->s, c->pc); c->pc = (uint16_t)(c->pc + (uint16_t)off); cyc = 9u; break; } /* LBSR */
                case 0x19u: { /* DAA */
#ifdef UN_COPROC_CPU_XTENSA_ASM
                    un_asm_m09_daa(c);
#else
                    uint16_t t = c->a;
                    uint8_t msn = (uint8_t)(c->a & 0xF0u), lsn = (uint8_t)(c->a & 0x0Fu);
                    if ((c->cc & M6809_CC_H) || lsn > 9u) t += 0x06u;
                    if ((c->cc & M6809_CC_C) || msn > 0x90u || (msn > 0x80u && lsn > 9u)) t += 0x60u;
                    c->a = (uint8_t)t;
                    c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z))
                            | ((c->a & 0x80u) ? M6809_CC_N : 0u)
                            | (c->a == 0u ? M6809_CC_Z : 0u)
                            | ((t & 0x100u) ? M6809_CC_C : 0u));
#endif
                    cyc = 2u;
                    break;
                }
                case 0x1Au: c->cc |= m09_f8(c, b); cyc = 3u; break; /* ORCC */
                case 0x1Cu: c->cc &= m09_f8(c, b); cyc = 3u; break; /* ANDCC */
                case 0x1Du: /* SEX */
                    c->a = (c->b & 0x80u) ? 0xFFu : 0x00u;
                    c->cc = (uint8_t)((c->cc & ~(M6809_CC_N | M6809_CC_Z))
                            | ((c->a & 0x80u) ? M6809_CC_N : 0u)
                            | ((c->a == 0u && c->b == 0u) ? M6809_CC_Z : 0u));
                    cyc = 2u;
                    break;
                case 0x1Eu: { /* EXG */
                    uint8_t pb = m09_f8(c, b);
                    uint16_t v1 = m09_tfr_get(c, (uint8_t)(pb >> 4));
                    uint16_t v2 = m09_tfr_get(c, (uint8_t)(pb & 0x0Fu));
                    m09_tfr_set(c, (uint8_t)(pb >> 4), v2);
                    m09_tfr_set(c, (uint8_t)(pb & 0x0Fu), v1);
                    cyc = 8u;
                    break;
                }
                case 0x1Fu: { /* TFR */
                    uint8_t pb = m09_f8(c, b);
                    uint16_t v = m09_tfr_get(c, (uint8_t)(pb >> 4));
                    m09_tfr_set(c, (uint8_t)(pb & 0x0Fu), v);
                    cyc = 6u;
                    break;
                }
                case 0x30u: { uint32_t ec = 0u; c->x = m09_ea_idx(c, b, &ec); c->cc = (uint8_t)((c->cc & ~M6809_CC_Z) | (c->x == 0u ? M6809_CC_Z : 0u)); cyc = 4u + ec; break; } /* LEAX */
                case 0x31u: { uint32_t ec = 0u; c->y = m09_ea_idx(c, b, &ec); c->cc = (uint8_t)((c->cc & ~M6809_CC_Z) | (c->y == 0u ? M6809_CC_Z : 0u)); cyc = 4u + ec; break; } /* LEAY */
                case 0x32u: { uint32_t ec = 0u; c->s = m09_ea_idx(c, b, &ec); c->nmi_armed = 1u; cyc = 4u + ec; break; } /* LEAS */
                case 0x33u: { uint32_t ec = 0u; c->u = m09_ea_idx(c, b, &ec); cyc = 4u + ec; break; } /* LEAU */
                case 0x34u: cyc = m09_push_mask(c, b, &c->s, m09_f8(c, b), 0); break; /* PSHS */
                case 0x35u: cyc = m09_pull_mask(c, b, &c->s, m09_f8(c, b), 0); break; /* PULS */
                case 0x36u: cyc = m09_push_mask(c, b, &c->u, m09_f8(c, b), 1); break; /* PSHU */
                case 0x37u: cyc = m09_pull_mask(c, b, &c->u, m09_f8(c, b), 1); break; /* PULU */
                case 0x39u: c->pc = m09_pull16(b, &c->s); cyc = 5u; break; /* RTS */
                case 0x3Au: c->x = (uint16_t)(c->x + c->b); cyc = 3u; break; /* ABX */
                case 0x3Bu: { /* RTI */
                    c->cc = m09_pull8(b, &c->s);
                    if (c->cc & M6809_CC_E) {
                        (void)m09_pull_mask(c, b, &c->s, 0xFEu, 0);
                        cyc = 15u;
                    } else {
                        c->pc = m09_pull16(b, &c->s);
                        cyc = 6u;
                    }
                    break;
                }
                case 0x3Cu: { /* CWAI */
                    c->cc &= m09_f8(c, b);
                    c->cc |= M6809_CC_E;
                    (void)m09_push_mask(c, b, &c->s, 0xFFu, 0);
                    c->halted = 1u;
                    cyc = 20u;
                    break;
                }
                case 0x3Du: { /* MUL */
                    uint16_t r = (uint16_t)c->a * (uint16_t)c->b;
                    m09_set_d(c, r);
                    c->cc = (uint8_t)((c->cc & ~(M6809_CC_Z | M6809_CC_C))
                            | (r == 0u ? M6809_CC_Z : 0u)
                            | ((c->b & 0x80u) ? M6809_CC_C : 0u));
                    cyc = 11u;
                    break;
                }
                case 0x3Fu: /* SWI */
                    m09_enter_int(c, b, 0xFFFAu, 0, (uint8_t)(M6809_CC_I | M6809_CC_F));
                    cyc = 19u;
                    break;
                default: cyc = 2u; break;
            }
        } else {
            /* 0x80..0xFF: ALU A/D/X/JSR (0x80..0xBF) and ALU B/D/U (0xC0..0xFF) */
            int is_b = (op >= 0xC0u);
            uint8_t mode = (uint8_t)((op >> 4) & 3u); /* 0=imm,1=dir,2=idx,3=ext */
            uint8_t lo = (uint8_t)(op & 0x0Fu);
            uint16_t ea = 0u;
            uint32_t ec = 0u;
            if (op == 0x8Du) { /* BSR */
                int8_t off = (int8_t)m09_f8(c, b);
                m09_push16(b, &c->s, c->pc);
                c->pc = (uint16_t)(c->pc + (uint16_t)(int16_t)off);
                cyc = 7u;
            } else {
                if (mode == 1u) { ea = (uint16_t)(((uint16_t)c->dp << 8) | m09_f8(c, b)); cyc = 4u; }
                else if (mode == 2u) { ea = m09_ea_idx(c, b, &ec); cyc = 4u + ec; }
                else if (mode == 3u) { ea = m09_f16(c, b); cyc = 5u; }
                else { cyc = 2u; }

                if (lo == 0x3u) { /* SUBD (A-group) / ADDD (B-group) */
                    uint16_t v = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                    m09_set_d(c, is_b ? m09_add16(c, m09_get_d(c), v) : m09_sub16(c, m09_get_d(c), v));
                    cyc += 2u;
                } else if (lo == 0xCu) { /* CMPX (A-group) / LDD (B-group) */
                    uint16_t v = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                    if (is_b) { m09_set_d(c, v); m09_nzv0_16(c, v); cyc += 1u; }
                    else { (void)m09_sub16(c, c->x, v); cyc += 2u; }
                } else if (lo == 0xDu) { /* JSR (A-group) / STD (B-group) */
                    if (!is_b) {
                        m09_push16(b, &c->s, c->pc);
                        c->pc = ea;
                        cyc += 3u;
                    } else if (mode != 0u) {
                        uint16_t dv = m09_get_d(c);
                        m09_wr16(b, ea, dv);
                        m09_nzv0_16(c, dv);
                        cyc += 1u;
                    }
                } else if (lo == 0xEu) { /* LDX (A-group) / LDU (B-group) */
                    uint16_t v = (mode == 0u) ? m09_f16(c, b) : m09_rd16(b, ea);
                    if (is_b) c->u = v; else c->x = v;
                    m09_nzv0_16(c, v);
                    cyc += 1u;
                } else if (lo == 0xFu && mode != 0u) { /* STX (A-group) / STU (B-group) */
                    uint16_t v = is_b ? c->u : c->x;
                    m09_wr16(b, ea, v);
                    m09_nzv0_16(c, v);
                    cyc += 1u;
                } else {
                    uint8_t *reg = is_b ? &c->b : &c->a;
                    if (lo == 0x7u && mode != 0u) { /* STA / STB */
                        m09_wr8(b, ea, *reg);
                        m09_nzv0_8(c, *reg);
                    } else {
                        uint8_t v = (mode == 0u) ? m09_f8(c, b) : m09_rd8(b, ea);
                        switch (lo) {
                            case 0x0u: *reg = m09_sub8(c, *reg, v, 0u); break;
                            case 0x1u: (void)m09_sub8(c, *reg, v, 0u); break;
                            case 0x2u: *reg = m09_sub8(c, *reg, v, (c->cc & M6809_CC_C) ? 1u : 0u); break;
                            case 0x4u: *reg &= v; m09_nzv0_8(c, *reg); break;
                            case 0x5u: m09_nzv0_8(c, (uint8_t)(*reg & v)); break;
                            case 0x6u: *reg = v; m09_nzv0_8(c, *reg); break;
                            case 0x8u: *reg ^= v; m09_nzv0_8(c, *reg); break;
                            case 0x9u: *reg = m09_add8(c, *reg, v, (c->cc & M6809_CC_C) ? 1u : 0u); break;
                            case 0xAu: *reg |= v; m09_nzv0_8(c, *reg); break;
                            case 0xBu: *reg = m09_add8(c, *reg, v, 0u); break;
                            default: break;
                        }
                    }
                }
            }
        }

        if (can_snap && bus_missed(b)) {
            *c = snap;
            break;
        }
        used += cyc;
        if (ext) {
            ext->total_cycles += cyc;
            if (ext->io_fast_fwd_until) {
                uint32_t target = ext->io_fast_fwd_until;
                ext->io_fast_fwd_until = 0u;
                if (target > ext->total_cycles && used < budget) {
                    uint32_t skip = target - ext->total_cycles;
                    if (skip > budget - used) skip = budget - used;
                    used += skip;
                    ext->total_cycles += skip;
                }
            }
            if (ext->stop_reason) break;
        }
    }
    return used;
}
#endif /* !CONFIG_ESPTOOLPY_FLASHSIZE_1MB */

