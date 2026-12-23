#include "uzenet_coproc.h"
#include <string.h>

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

static uint8_t *bus_translate_ex(coproc_cpu_bus_t *bus, uint32_t addr, int is_write,
                                 int bypass_ro, uint8_t *out_fill) {
    if (out_fill) *out_fill = 0u;
    coproc_cpu_ext_t *ext = bus->ext;
    if (ext && ext->mem_map_enabled) {
        uint8_t vpage = (uint8_t)((addr >> COPROC_PAGE_SHIFT) & 0x0Fu);
        uint16_t off = (uint16_t)(addr & (COPROC_PAGE_SIZE - 1u));
        const coproc_mem_region_t *r = &ext->mem_map[vpage];
        uint16_t limit = r->limit_bytes ? r->limit_bytes : COPROC_PAGE_SIZE;
        if (out_fill) *out_fill = r->fill_byte;
        if (r->kind == COPROC_MAP_UNMAPPED || off >= limit) return NULL;
        if (r->kind == COPROC_MAP_ARENA_RW || r->kind == COPROC_MAP_ARENA_RO) {
            if (is_write && !bypass_ro && r->kind == COPROC_MAP_ARENA_RO) return NULL;
            if (!ext->slot_ptr_cb) return NULL;
            uint16_t ssz = 0;
            uint8_t *smem = ext->slot_ptr_cb(ext->cb_ctx, r->slot_id, &ssz);
            if (!smem || (uint32_t)r->slot_off + off >= ssz) return NULL;
            return &smem[r->slot_off + off];
        }
        if (r->kind == COPROC_MAP_FLASH_RO) {
            if (is_write) return NULL;
            if (!ext->flash_cache || !bus->flash_read_fn) return NULL;
            if (!ext->flash_cache_valid || ext->flash_cache_page != r->slot_off) {
                uint32_t foff = (uint32_t)r->slot_off << COPROC_PAGE_SHIFT;
                if (bus->flash_read_fn(bus->plat_user, foff, ext->flash_cache, COPROC_PAGE_SIZE) != 0)
                    return NULL;
                ext->flash_cache_page = r->slot_off;
                ext->flash_cache_valid = 1u;
            }
            return &ext->flash_cache[off];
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
    uint8_t st = ext->vm_step_cb(ext->cb_ctx, &ext->io_vm, ext->io_fuel ? ext->io_fuel : 512u, &steps, &fault);
    if (st != COPROC_VM_STATUS_YIELDED) ext->io_vm_started = 0u;
    memcpy(&mb, data + ext->io_mbox_off, sizeof(mb));
    ext->io_irq_level = (mb.ctl_flags & 1u) ? 1u : 0u;
    if (mb.ctl_flags & 2u) ext->io_nmi_edge = 1u;
    ext->io_next_event = mb.next_event_cyc;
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
    uint8_t fill = 0u;
    uint8_t *p = bus_translate_ex(bus, addr, 0, 0, &fill);
    return p ? *p : fill;
}

void coproc_cpu_bus_write(coproc_cpu_bus_t *bus, uint32_t addr, uint8_t val, int bypass_ro) {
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

static inline int pager_apply_bank_rules(coproc_pager_t *pg, uint32_t addr, uint8_t v, int is_write) {
    int swallow = 0;
    if (!pg || pg->mode == COPROC_PAGER_OFF || pg->bank_rule_count == 0u) return 0;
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
    }
    return 0;
}

static inline uint8_t mem_rd(coproc_cpu_bus_t *b, uint32_t addr) {
    if (b->a2600) return coproc_a2600_bus_rd(b->a2600, (uint16_t)addr);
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
    pager_apply_bank_rules(b->pager, addr, v, 0);
    return v;
}
static inline void mem_wr(coproc_cpu_bus_t *b, uint32_t addr, uint8_t v) {
    if (b->a2600) {
        coproc_a2600_bus_wr(b->a2600, (uint16_t)addr, v);
        return;
    }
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
    if (pager_apply_bank_rules(b->pager, addr, v, 1)) return;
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
static inline int bus_missed(const coproc_cpu_bus_t *b) {
    return (b->pager && b->pager->page_miss) ||
           (b->ext && b->ext->stop_reason == COPROC_CPU_STATUS_IO_READ);
}
static inline int bus_has_vectors(const coproc_cpu_bus_t *b) {
    return b && (b->a2600 != NULL ||
                 (b->mem && b->mem_sz >= 0xFFFEu) ||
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

static inline void p65_set_zn(coproc_6502_t *c, uint8_t v) {
    c->p = (uint8_t)((c->p & ~(P65_Z | P65_N)) | (v == 0 ? P65_Z : 0u) | (v & 0x80u));
}
static inline void p65_push(coproc_6502_t *c, coproc_cpu_bus_t *b, uint8_t v) {
    mem_wr(b, 0x0100u + c->sp, v);
    c->sp--;
}
static inline uint8_t p65_pop(coproc_6502_t *c, coproc_cpu_bus_t *b) {
    c->sp++;
    return mem_rd(b, 0x0100u + c->sp);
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

uint32_t coproc_6502_step(coproc_6502_t *c, coproc_cpu_bus_t *b, uint32_t budget) {
    uint32_t used = 0;
    coproc_cpu_ext_t *ext = b ? b->ext : NULL;
    if (!b || ((!b->mem || !b->mem_sz) && !(ext && ext->mem_map_enabled) && !b->a2600) || c->halted) return 0;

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
        coproc_6502_t snap = *c;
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
        if (c->nmi_pending) {
            c->nmi_pending = 0;
            p65_push16(c, b, c->pc);
            p65_push(c, b, (uint8_t)((c->p & ~P65_B) | P65_U));
            c->p |= P65_I;
            c->pc = mem_rd16(b, 0xFFFAu);
            if (bus_missed(b)) { *c = snap; break; }
            used += 7u;
            if (ext) ext->total_cycles += 7u;
            continue;
        }
        if ((c->irq_pending || c->irq_level || (ext && ext->io_irq_level)) && !(c->p & P65_I)) {
            c->irq_pending = 0;
            p65_push16(c, b, c->pc);
            p65_push(c, b, (uint8_t)((c->p & ~P65_B) | P65_U));
            c->p |= P65_I;
            c->pc = mem_rd16(b, 0xFFFEu);
            if (bus_missed(b)) { *c = snap; break; }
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
        if (bus_missed(b)) { *c = snap; break; }
        uint32_t cyc = 2u;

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
                    addr = (uint16_t)mem_rd(b, zp) | (uint16_t)((uint16_t)mem_rd(b, (uint8_t)(zp + 1u)) << 8);
                    cyc = 6u; break;
                }
                case 1: addr = p65_fetch(c, b); cyc = 3u; break;
                case 2: val = p65_fetch(c, b); cyc = 2u; break;
                case 3: addr = p65_fetch16(c, b); cyc = 4u; break;
                case 4: {
                    uint8_t zp = p65_fetch(c, b);
                    uint16_t base = (uint16_t)mem_rd(b, zp) | (uint16_t)((uint16_t)mem_rd(b, (uint8_t)(zp + 1u)) << 8);
                    addr = (uint16_t)(base + c->y);
                    cyc = ((base & 0xFF00u) != (addr & 0xFF00u) || aaa == 4u) ? 6u : 5u;
                    break;
                }
                case 5: addr = (uint8_t)(p65_fetch(c, b) + c->x); cyc = 4u; break;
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
                if (b->mem_sz >= 0xFFFEu || (b->pager && b->pager->mode != COPROC_PAGER_OFF))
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
            case 0x0A: c->p = (uint8_t)((c->p & ~P65_C) | ((c->a & 0x80u) ? P65_C : 0u)); c->a <<= 1; p65_set_zn(c, c->a); break;
            case 0x4A: c->p = (uint8_t)((c->p & ~P65_C) | (c->a & 1u)); c->a >>= 1; p65_set_zn(c, c->a); break;
            case 0x2A: { uint8_t ci = (c->p & P65_C) ? 1u : 0u; c->p = (uint8_t)((c->p & ~P65_C) | ((c->a & 0x80u) ? P65_C : 0u)); c->a = (uint8_t)((c->a << 1) | ci); p65_set_zn(c, c->a); break; }
            case 0x6A: { uint8_t ci = (c->p & P65_C) ? 0x80u : 0u; c->p = (uint8_t)((c->p & ~P65_C) | (c->a & 1u)); c->a = (uint8_t)((c->a >> 1) | ci); p65_set_zn(c, c->a); break; }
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
            case 0xA6: c->x = mem_rd(b, p65_fetch(c, b)); p65_set_zn(c, c->x); cyc = 3u; break;
            case 0xB6: c->x = mem_rd(b, (uint8_t)(p65_fetch(c, b) + c->y)); p65_set_zn(c, c->x); cyc = 4u; break;
            case 0xAE: c->x = mem_rd(b, p65_fetch16(c, b)); p65_set_zn(c, c->x); cyc = 4u; break;
            case 0xBE: c->x = mem_rd(b, (uint16_t)(p65_fetch16(c, b) + c->y)); p65_set_zn(c, c->x); cyc = 4u; break;
            case 0xA0: c->y = p65_fetch(c, b); p65_set_zn(c, c->y); break;
            case 0xA4: c->y = mem_rd(b, p65_fetch(c, b)); p65_set_zn(c, c->y); cyc = 3u; break;
            case 0xB4: c->y = mem_rd(b, (uint8_t)(p65_fetch(c, b) + c->x)); p65_set_zn(c, c->y); cyc = 4u; break;
            case 0xAC: c->y = mem_rd(b, p65_fetch16(c, b)); p65_set_zn(c, c->y); cyc = 4u; break;
            case 0xBC: c->y = mem_rd(b, (uint16_t)(p65_fetch16(c, b) + c->x)); p65_set_zn(c, c->y); cyc = 4u; break;
            case 0x86: mem_wr(b, p65_fetch(c, b), c->x); cyc = 3u; break;
            case 0x96: mem_wr(b, (uint8_t)(p65_fetch(c, b) + c->y), c->x); cyc = 4u; break;
            case 0x8E: mem_wr(b, p65_fetch16(c, b), c->x); cyc = 4u; break;
            case 0x84: mem_wr(b, p65_fetch(c, b), c->y); cyc = 3u; break;
            case 0x94: mem_wr(b, (uint8_t)(p65_fetch(c, b) + c->x), c->y); cyc = 4u; break;
            case 0x8C: mem_wr(b, p65_fetch16(c, b), c->y); cyc = 4u; break;
            case 0xE0: p65_cmp(c, c->x, p65_fetch(c, b)); break;
            case 0xE4: p65_cmp(c, c->x, mem_rd(b, p65_fetch(c, b))); cyc = 3u; break;
            case 0xEC: p65_cmp(c, c->x, mem_rd(b, p65_fetch16(c, b))); cyc = 4u; break;
            case 0xC0: p65_cmp(c, c->y, p65_fetch(c, b)); break;
            case 0xC4: p65_cmp(c, c->y, mem_rd(b, p65_fetch(c, b))); cyc = 3u; break;
            case 0xCC: p65_cmp(c, c->y, mem_rd(b, p65_fetch16(c, b))); cyc = 4u; break;
            case 0x24: {
                uint8_t v = mem_rd(b, p65_fetch(c, b));
                c->p = (uint8_t)((c->p & ~(P65_Z | P65_V | P65_N)) | ((c->a & v) == 0 ? P65_Z : 0u) | (v & (P65_V | P65_N)));
                cyc = 3u; break;
            }
            case 0x2C: {
                uint8_t v = mem_rd(b, p65_fetch16(c, b));
                c->p = (uint8_t)((c->p & ~(P65_Z | P65_V | P65_N)) | ((c->a & v) == 0 ? P65_Z : 0u) | (v & (P65_V | P65_N)));
                cyc = 4u; break;
            }
            case 0xE6: { uint16_t a = p65_fetch(c, b); uint8_t v = (uint8_t)(mem_rd(b, a) + 1u); mem_wr(b, a, v); p65_set_zn(c, v); cyc = 5u; break; }
            case 0xF6: { uint16_t a = (uint8_t)(p65_fetch(c, b) + c->x); uint8_t v = (uint8_t)(mem_rd(b, a) + 1u); mem_wr(b, a, v); p65_set_zn(c, v); cyc = 6u; break; }
            case 0xEE: { uint16_t a = p65_fetch16(c, b); uint8_t v = (uint8_t)(mem_rd(b, a) + 1u); mem_wr(b, a, v); p65_set_zn(c, v); cyc = 6u; break; }
            case 0xFE: { uint16_t a = (uint16_t)(p65_fetch16(c, b) + c->x); uint8_t v = (uint8_t)(mem_rd(b, a) + 1u); mem_wr(b, a, v); p65_set_zn(c, v); cyc = 7u; break; }
            case 0xC6: { uint16_t a = p65_fetch(c, b); uint8_t v = (uint8_t)(mem_rd(b, a) - 1u); mem_wr(b, a, v); p65_set_zn(c, v); cyc = 5u; break; }
            case 0xD6: { uint16_t a = (uint8_t)(p65_fetch(c, b) + c->x); uint8_t v = (uint8_t)(mem_rd(b, a) - 1u); mem_wr(b, a, v); p65_set_zn(c, v); cyc = 6u; break; }
            case 0xCE: { uint16_t a = p65_fetch16(c, b); uint8_t v = (uint8_t)(mem_rd(b, a) - 1u); mem_wr(b, a, v); p65_set_zn(c, v); cyc = 6u; break; }
            case 0xDE: { uint16_t a = (uint16_t)(p65_fetch16(c, b) + c->x); uint8_t v = (uint8_t)(mem_rd(b, a) - 1u); mem_wr(b, a, v); p65_set_zn(c, v); cyc = 7u; break; }
            case 0x06: case 0x16: case 0x0E: case 0x1E:
            case 0x26: case 0x36: case 0x2E: case 0x3E:
            case 0x46: case 0x56: case 0x4E: case 0x5E:
            case 0x66: case 0x76: case 0x6E: case 0x7E: {
                uint16_t a;
                uint8_t mode = (uint8_t)((op >> 2) & 0x07u);
                if (mode == 1u) { a = p65_fetch(c, b); cyc = 5u; }
                else if (mode == 5u) { a = (uint8_t)(p65_fetch(c, b) + c->x); cyc = 6u; }
                else if (mode == 3u) { a = p65_fetch16(c, b); cyc = 6u; }
                else { a = (uint16_t)(p65_fetch16(c, b) + c->x); cyc = 7u; }
                uint8_t v = mem_rd(b, a);
                uint8_t ci = (c->p & P65_C) ? 1u : 0u;
                switch (op >> 5) {
                    case 0: c->p = (uint8_t)((c->p & ~P65_C) | ((v & 0x80u) ? P65_C : 0u)); v <<= 1; break;
                    case 1: c->p = (uint8_t)((c->p & ~P65_C) | ((v & 0x80u) ? P65_C : 0u)); v = (uint8_t)((v << 1) | ci); break;
                    case 2: c->p = (uint8_t)((c->p & ~P65_C) | (v & 1u)); v >>= 1; break;
                    case 3: c->p = (uint8_t)((c->p & ~P65_C) | (v & 1u)); v = (uint8_t)((v >> 1) | (ci ? 0x80u : 0u)); break;
                }
                mem_wr(b, a, v);
                p65_set_zn(c, v);
                break;
            }
            /* Common unofficial NMOS 6502/6507 opcodes used by Atari 2600 carts */
            case 0x04: case 0x44: case 0x64: (void)p65_fetch(c, b); cyc = 3u; break; /* NOP zp */
            case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4:
                (void)p65_fetch(c, b); cyc = 4u; break; /* NOP zp,X */
            case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2:
                (void)p65_fetch(c, b); cyc = 2u; break; /* NOP #imm */
            case 0x0C: (void)p65_fetch16(c, b); cyc = 4u; break; /* NOP abs */
            case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC: {
                uint16_t base = p65_fetch16(c, b);
                uint16_t a = (uint16_t)(base + c->x);
                cyc = ((base & 0xFF00u) != (a & 0xFF00u)) ? 5u : 4u;
                break; /* NOP abs,X */
            }
            case 0xA7: { uint8_t v = mem_rd(b, p65_fetch(c, b)); c->a = c->x = v; p65_set_zn(c, v); cyc = 3u; break; } /* LAX zp */
            case 0xB7: { uint8_t v = mem_rd(b, (uint8_t)(p65_fetch(c, b) + c->y)); c->a = c->x = v; p65_set_zn(c, v); cyc = 4u; break; }
            case 0xAF: { uint8_t v = mem_rd(b, p65_fetch16(c, b)); c->a = c->x = v; p65_set_zn(c, v); cyc = 4u; break; }
            case 0xBF: { uint16_t base = p65_fetch16(c, b); uint16_t a = (uint16_t)(base + c->y); uint8_t v = mem_rd(b, a); c->a = c->x = v; p65_set_zn(c, v); cyc = ((base & 0xFF00u) != (a & 0xFF00u)) ? 5u : 4u; break; }
            case 0xA3: { uint8_t zp = (uint8_t)(p65_fetch(c, b) + c->x); uint16_t a = (uint16_t)mem_rd(b, zp) | (uint16_t)((uint16_t)mem_rd(b, (uint8_t)(zp + 1u)) << 8); uint8_t v = mem_rd(b, a); c->a = c->x = v; p65_set_zn(c, v); cyc = 6u; break; }
            case 0xB3: { uint8_t zp = p65_fetch(c, b); uint16_t base = (uint16_t)mem_rd(b, zp) | (uint16_t)((uint16_t)mem_rd(b, (uint8_t)(zp + 1u)) << 8); uint16_t a = (uint16_t)(base + c->y); uint8_t v = mem_rd(b, a); c->a = c->x = v; p65_set_zn(c, v); cyc = ((base & 0xFF00u) != (a & 0xFF00u)) ? 6u : 5u; break; }
            case 0x87: mem_wr(b, p65_fetch(c, b), (uint8_t)(c->a & c->x)); cyc = 3u; break; /* SAX zp */
            case 0x97: mem_wr(b, (uint8_t)(p65_fetch(c, b) + c->y), (uint8_t)(c->a & c->x)); cyc = 4u; break;
            case 0x8F: mem_wr(b, p65_fetch16(c, b), (uint8_t)(c->a & c->x)); cyc = 4u; break;
            case 0x83: { uint8_t zp = (uint8_t)(p65_fetch(c, b) + c->x); uint16_t a = (uint16_t)mem_rd(b, zp) | (uint16_t)((uint16_t)mem_rd(b, (uint8_t)(zp + 1u)) << 8); mem_wr(b, a, (uint8_t)(c->a & c->x)); cyc = 6u; break; }
            case 0xC7: { uint16_t a = p65_fetch(c, b); uint8_t v = (uint8_t)(mem_rd(b, a) - 1u); mem_wr(b, a, v); p65_cmp(c, c->a, v); cyc = 5u; break; } /* DCP zp */
            case 0xD7: { uint16_t a = (uint8_t)(p65_fetch(c, b) + c->x); uint8_t v = (uint8_t)(mem_rd(b, a) - 1u); mem_wr(b, a, v); p65_cmp(c, c->a, v); cyc = 6u; break; }
            case 0xCF: { uint16_t a = p65_fetch16(c, b); uint8_t v = (uint8_t)(mem_rd(b, a) - 1u); mem_wr(b, a, v); p65_cmp(c, c->a, v); cyc = 6u; break; }
            case 0xDF: { uint16_t a = (uint16_t)(p65_fetch16(c, b) + c->x); uint8_t v = (uint8_t)(mem_rd(b, a) - 1u); mem_wr(b, a, v); p65_cmp(c, c->a, v); cyc = 7u; break; }
            case 0xCB: { uint8_t imm = p65_fetch(c, b); uint8_t ax = (uint8_t)(c->a & c->x); c->p = (uint8_t)((c->p & ~P65_C) | (ax >= imm ? P65_C : 0u)); c->x = (uint8_t)(ax - imm); p65_set_zn(c, c->x); cyc = 2u; break; } /* SBX #imm */
            case 0x4B: { c->a &= p65_fetch(c, b); c->p = (uint8_t)((c->p & ~P65_C) | (c->a & 1u)); c->a >>= 1; p65_set_zn(c, c->a); cyc = 2u; break; } /* ALR #imm */
            case 0x0B: case 0x2B: { c->a &= p65_fetch(c, b); p65_set_zn(c, c->a); c->p = (uint8_t)((c->p & ~P65_C) | ((c->a & 0x80u) ? P65_C : 0u)); cyc = 2u; break; } /* ANC #imm */
            case 0xEB: { p65_sbc(c, p65_fetch(c, b)); cyc = 2u; break; } /* USBC #imm */
            default: cyc = 2u; break;
        }
finish_ins:
        if (bus_missed(b) || (b->beam && (b->beam->sync_hit || b->beam->tape_full))) {
            *c = snap;
            if (b->beam) {
                b->beam->tape_count = tape_snap;
                b->beam->beam_cyc = cyc_snap;
                b->beam->eol_snapped = 0u;
            }
            break;
        }
        if (b->beam && b->beam->enabled) {
            if (b->beam->eol_snapped) b->beam->eol_snapped = 0u;
            else b->beam->beam_cyc += cyc;
        }
        if (b->a2600) {
            uint32_t stall = coproc_a2600_tick(b->a2600, cyc);
            cyc += stall;
        }
        used += cyc;
        if (ext) {
            ext->total_cycles += cyc;
            if (ext->stop_reason) break;
        }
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

static uint8_t z80_parity(uint8_t v) {
    v ^= v >> 4; v ^= v >> 2; v ^= v >> 1;
    return (v & 1u) ? 0u : Z80_P;
}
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
    switch (idx & 7u) {
        case 0: return c->b; case 1: return c->c; case 2: return c->d; case 3: return c->e;
        case 4: return c->h; case 5: return c->l; case 6: return mem_rd(b, z80_hl(c)); default: return c->a;
    }
}
static void z80_wr_r(coproc_z80_t *c, coproc_cpu_bus_t *b, uint8_t idx, uint8_t v) {
    switch (idx & 7u) {
        case 0: c->b = v; break; case 1: c->c = v; break; case 2: c->d = v; break; case 3: c->e = v; break;
        case 4: c->h = v; break; case 5: c->l = v; break; case 6: mem_wr(b, z80_hl(c), v); break; default: c->a = v; break;
    }
}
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
static uint32_t z80_exec_cb(coproc_z80_t *c, coproc_cpu_bus_t *b) {
    uint8_t op = z80_fetch(c, b);
    uint8_t x = (uint8_t)(op >> 6), y = (uint8_t)((op >> 3) & 7u), z = (uint8_t)(op & 7u);
    uint8_t v = z80_rd_r(c, b, z);
    if (x == 0u) {
        z80_wr_r(c, b, z, z80_cb_shift(c, y, v));
    } else if (x == 1u) {
        if (c->sm83_mode) {
            c->f = (uint8_t)((c->f & SM83_C) | SM83_H | (((v & (uint8_t)(1u << y)) == 0u) ? SM83_Z : 0u));
        } else {
            c->f = (uint8_t)((c->f & Z80_C) | Z80_H | (((v & (uint8_t)(1u << y)) == 0u) ? Z80_Z : 0u));
        }
    } else if (x == 2u) z80_wr_r(c, b, z, (uint8_t)(v & ~(1u << y)));
    else z80_wr_r(c, b, z, (uint8_t)(v | (1u << y)));
    return (z == 6u) ? ((x == 1u) ? 12u : 15u) : 8u;
}
static uint32_t z80_exec_idx(coproc_z80_t *c, coproc_cpu_bus_t *b, uint16_t *idx) {
    uint8_t sub = z80_fetch(c, b);
    switch (sub) {
        case 0x09: case 0x19: case 0x29: case 0x39: {
            uint16_t rp = (sub == 0x29) ? *idx : z80_rd_rp(c, (uint8_t)(sub >> 4));
            uint32_t sum = (uint32_t)*idx + rp;
            c->f = (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) |
                             (((((*idx) & 0x0FFFu) + (rp & 0x0FFFu)) > 0x0FFFu) ? Z80_H : 0u) |
                             (sum > 0xFFFFu ? Z80_C : 0u));
            *idx = (uint16_t)sum;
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
                c->f = (uint8_t)((c->f & Z80_C) | Z80_H | (((v & (uint8_t)(1u << y)) == 0u) ? Z80_Z : 0u));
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
static void z80_io_out(coproc_cpu_bus_t *b, uint8_t port, uint8_t v) {
    coproc_mmio_t *m = b->mmio;
    if (m && m->apu_write && (m->apu_mmio_flags & COPROC_APU_MMIO_Z80_IO) &&
        port >= m->apu_mmio_lo && port <= m->apu_mmio_hi) {
        m->apu_write(m->apu_ctx, port, v);
        if (m->apu_mmio_flags & COPROC_APU_MMIO_SWALLOW) return;
    }
    coproc_cpu_ext_t *ext = b->ext;
    if (ext && ext->io_mode != COPROC_IO_HOOK_OFF &&
        (ext->io_flags & COPROC_IO_HOOK_FLAG_Z80_IO) &&
        port >= ext->io_lo && port <= ext->io_hi) {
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
    if (m && m->log_enabled && m->log_buf &&
        (m->log_flags & COPROC_MMIO_LOG_Z80_IO) &&
        port >= m->log_lo && port <= m->log_hi) {
        mmio_log_push(m, port, v);
    }
}
static uint8_t z80_io_in(coproc_cpu_bus_t *b, uint8_t port) {
    coproc_cpu_ext_t *ext = b->ext;
    if (ext && ext->io_mode != COPROC_IO_HOOK_OFF &&
        (ext->io_flags & COPROC_IO_HOOK_FLAG_Z80_IO) &&
        port >= ext->io_lo && port <= ext->io_hi) {
        if (ext->io_mode == COPROC_IO_HOOK_TRAP) {
            if (ext->trap_reply_ready && ext->trap_reply_addr == (uint16_t)port) {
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
    coproc_mmio_t *m = b->mmio;
    if (m && m->log_enabled && m->log_buf &&
        (m->log_flags & (COPROC_MMIO_LOG_Z80_IO | COPROC_MMIO_LOG_TRAP_READS)) ==
            (COPROC_MMIO_LOG_Z80_IO | COPROC_MMIO_LOG_TRAP_READS) &&
        port >= m->log_lo && port <= m->log_hi) {
        mmio_log_push(m, port, 0u);
    }
    return 0u;
}
static inline void z80_set_szp(coproc_z80_t *c, uint8_t v) {
    c->f = (uint8_t)((c->f & Z80_C) | (v & Z80_S) | (v == 0u ? Z80_Z : 0u) | z80_parity(v));
}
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
            uint8_t r = (uint8_t)((op >> 3) & 7u);
            uint8_t v = (r == 0) ? c->b : (r == 1) ? c->c : (r == 2) ? c->d : (r == 3) ? c->e
                      : (r == 4) ? c->h : (r == 5) ? c->l : c->a;
            z80_io_out(b, c->c, v);
            return 12u;
        }
        case 0x40: case 0x48: case 0x50: case 0x58: case 0x60: case 0x68: case 0x78: {
            /* IN r, (C) */
            uint8_t v = z80_io_in(b, c->c);
            uint8_t r = (uint8_t)((op >> 3) & 7u);
            if (r == 0) c->b = v; else if (r == 1) c->c = v; else if (r == 2) c->d = v;
            else if (r == 3) c->e = v; else if (r == 4) c->h = v; else if (r == 5) c->l = v;
            else if (r == 7) c->a = v;
            z80_set_szp(c, v);
            return 12u;
        }
        case 0x42: case 0x52: case 0x62: case 0x72: {
            /* SBC HL, rr */
            uint16_t hl = z80_hl(c), rp = z80_rd_rp(c, (uint8_t)((op >> 4) & 3u));
            uint32_t ci = z80_get_c(c);
            uint32_t diff = (uint32_t)hl - rp - ci;
            uint16_t r16 = (uint16_t)diff;
            uint8_t ov = (((hl ^ rp) & (hl ^ r16)) & 0x8000u) != 0u;
            uint8_t hc = (((hl & 0x0FFFu) < (rp & 0x0FFFu) + ci)) ? 1u : 0u;
            c->f = (uint8_t)(((r16 >> 8) & Z80_S) | (r16 == 0u ? Z80_Z : 0u) |
                             (hc ? Z80_H : 0u) | (ov ? Z80_P : 0u) | Z80_N |
                             (diff > 0xFFFFu ? Z80_C : 0u));
            c->h = (uint8_t)(r16 >> 8); c->l = (uint8_t)r16; return 15u;
        }
        case 0x4A: case 0x5A: case 0x6A: case 0x7A: {
            /* ADC HL, rr */
            uint16_t hl = z80_hl(c), rp = z80_rd_rp(c, (uint8_t)((op >> 4) & 3u));
            uint32_t ci = z80_get_c(c);
            uint32_t sum = (uint32_t)hl + rp + ci;
            uint16_t r16 = (uint16_t)sum;
            uint8_t ov = ((~(hl ^ rp) & (hl ^ r16)) & 0x8000u) != 0u;
            uint8_t hc = (((hl & 0x0FFFu) + (rp & 0x0FFFu) + ci) > 0x0FFFu) ? 1u : 0u;
            c->f = (uint8_t)(((r16 >> 8) & Z80_S) | (r16 == 0u ? Z80_Z : 0u) |
                             (hc ? Z80_H : 0u) | (ov ? Z80_P : 0u) |
                             (sum > 0xFFFFu ? Z80_C : 0u));
            c->h = (uint8_t)(r16 >> 8); c->l = (uint8_t)r16; return 15u;
        }
        case 0x67: { /* RRD */
            uint16_t hl = z80_hl(c);
            uint8_t m = mem_rd(b, hl), a_lo = (uint8_t)(c->a & 0x0Fu);
            c->a = (uint8_t)((c->a & 0xF0u) | (m & 0x0Fu));
            mem_wr(b, hl, (uint8_t)((a_lo << 4) | (m >> 4)));
            z80_set_szp(c, c->a);
            return 18u;
        }
        case 0x6F: { /* RLD */
            uint16_t hl = z80_hl(c);
            uint8_t m = mem_rd(b, hl), a_lo = (uint8_t)(c->a & 0x0Fu);
            c->a = (uint8_t)((c->a & 0xF0u) | (m >> 4));
            mem_wr(b, hl, (uint8_t)((m << 4) | a_lo));
            z80_set_szp(c, c->a);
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
            uint8_t m = mem_rd(b, hl), r = (uint8_t)(c->a - m);
            hl = (uint16_t)(hl + step); bc--;
            c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl;
            c->b = (uint8_t)(bc >> 8); c->c = (uint8_t)bc;
            c->f = (uint8_t)((c->f & Z80_C) | (r & Z80_S) | (r == 0u ? Z80_Z : 0u) |
                             (((c->a & 0x0Fu) < (m & 0x0Fu)) ? Z80_H : 0u) |
                             (bc ? Z80_P : 0u) | Z80_N);
            if ((op & 0x10u) && bc && r != 0u) { c->pc = (uint16_t)(c->pc - 2u); return 21u; }
            return 16u;
        }
        case 0xA2: case 0xB2: case 0xAA: case 0xBA: {
            int step = (op & 0x08u) ? -1 : 1;
            uint16_t hl = z80_hl(c);
            mem_wr(b, hl, z80_io_in(b, c->c));
            hl = (uint16_t)(hl + step); c->b--;
            c->h = (uint8_t)(hl >> 8); c->l = (uint8_t)hl;
            c->f = (uint8_t)((c->f & Z80_C) | (c->b == 0u ? Z80_Z : 0u) | Z80_N);
            if ((op & 0x10u) && c->b) { c->pc = (uint16_t)(c->pc - 2u); return 21u; }
            return 16u;
        }
        case 0xA3: case 0xB3: case 0xAB: case 0xBB: {
            int step = (op & 0x08u) ? -1 : 1;
            uint16_t hl = z80_hl(c);
            z80_io_out(b, c->c, mem_rd(b, hl));
            hl = (uint16_t)(hl + step); c->b--;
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
            if (ext->io_irq_level) {
                c->irq_pending = 1u;
            }
        }
        coproc_z80_t snap = *c;
        if (c->nmi_pending) {
            c->nmi_pending = 0; c->halted = 0; c->iff2 = c->iff1; c->iff1 = 0;
            z80_push16(c, b, c->pc); c->pc = 0x0066u;
            if (bus_missed(b)) { *c = snap; break; }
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
            if (bus_missed(b)) { *c = snap; break; }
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
        if (bus_missed(b)) { *c = snap; break; }
        c->r = (uint8_t)((c->r & 0x80u) | ((c->r + 1u) & 0x7Fu));
        uint32_t cyc = 4u;

        if (op == 0x76) { c->halted = 1; used += 4u; break; }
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
                    uint8_t u = (uint8_t)d;
                    c->f = (uint8_t)((((c->sp & 0x0Fu) + (u & 0x0Fu)) > 0x0Fu ? SM83_H : 0u) |
                                     (((c->sp & 0xFFu) + u) > 0xFFu ? SM83_C : 0u));
                    c->sp = (uint16_t)(c->sp + d); cyc = 16u;
                } else if (z80_cc(c, 5u)) { c->pc = z80_pop16(c, b); cyc = 11u; } else cyc = 5u;
                break;
            case 0xF8:
                if (c->sm83_mode) {
                    int8_t d = (int8_t)z80_fetch(c, b);
                    uint8_t u = (uint8_t)d;
                    c->f = (uint8_t)((((c->sp & 0x0Fu) + (u & 0x0Fu)) > 0x0Fu ? SM83_H : 0u) |
                                     (((c->sp & 0xFFu) + u) > 0xFFu ? SM83_C : 0u));
                    uint16_t res = (uint16_t)(c->sp + d);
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
                c->a = a; cyc = 4u; break;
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
                if (!c->sm83_mode) { z80_io_out(b, z80_fetch(c, b), c->a); cyc = 11u; }
                else cyc = 4u;
                break;
            case 0xDB:
                if (!c->sm83_mode) { c->a = z80_io_in(b, z80_fetch(c, b)); cyc = 11u; }
                else cyc = 4u;
                break;
            case 0x07: { uint8_t co = (c->a >> 7) & 1u; c->a = (uint8_t)((c->a << 1) | co); c->f = c->sm83_mode ? (uint8_t)(co ? SM83_C : 0u) : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | co); break; }
            case 0x0F: { uint8_t co = c->a & 1u; c->a = (uint8_t)((c->a >> 1) | (co << 7)); c->f = c->sm83_mode ? (uint8_t)(co ? SM83_C : 0u) : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | co); break; }
            case 0x17: { uint8_t ci = z80_get_c(c), co = (c->a >> 7) & 1u; c->a = (uint8_t)((c->a << 1) | ci); c->f = c->sm83_mode ? (uint8_t)(co ? SM83_C : 0u) : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | co); break; }
            case 0x1F: { uint8_t ci = z80_get_c(c), co = c->a & 1u; c->a = (uint8_t)((c->a >> 1) | (ci << 7)); c->f = c->sm83_mode ? (uint8_t)(co ? SM83_C : 0u) : (uint8_t)((c->f & (Z80_S | Z80_Z | Z80_P)) | co); break; }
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
        if (bus_missed(b)) { *c = snap; break; }
        used += cyc;
        if (ext) ext->total_cycles += cyc;
    }
    return used;
}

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

    while (used < budget && !c->halted && !bus_missed(b)) {
        coproc_68k_t snap = *c;
        uint8_t ipl = (uint8_t)((c->sr >> 8) & 7u);
        if (c->nmi_pending || (c->irq_pending && c->irq_level > ipl)) {
            uint8_t lvl = c->nmi_pending ? 7u : c->irq_level;
            c->nmi_pending = 0; c->irq_pending = 0;
            uint16_t old_sr = c->sr;
            c->sr = (uint16_t)((c->sr | M68_S) & (uint16_t)~0x0700u) | (uint16_t)((uint16_t)lvl << 8);
            m68_push32(c, b, c->pc);
            m68_push16(c, b, old_sr);
            c->pc = mem_rd32_be(b, (uint32_t)(24u + lvl) * 4u);
            if (bus_missed(b)) { *c = snap; break; }
            used += 44u; continue;
        }

        uint16_t op = m68_fetch16(c, b);
        if (bus_missed(b)) { *c = snap; break; }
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
        if (bus_missed(b)) { *c = snap; break; }
        used += cyc;
    }
    return used;
}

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
                uint16_t fpage = (uint16_t)(byte_off >> 12);
                uint16_t foff  = (uint16_t)(byte_off & 0x0FFFu);
                if (!ext->flash_cache_valid || ext->flash_cache_page != fpage) {
                    if (b->flash_read_fn(b->plat_user, (uint32_t)fpage << 12,
                                         ext->flash_cache, COPROC_PAGE_SIZE) != 0) {
                        return 0xFFFFu;
                    }
                    ext->flash_cache_page = fpage;
                    ext->flash_cache_valid = 1u;
                }
                return (uint16_t)((uint16_t)ext->flash_cache[foff] |
                                  ((uint16_t)ext->flash_cache[foff + 1u] << 8));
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
                    uint8_t rr = (uint8_t)((w1 >> 6) & 3u);
                    uint16_t target = (uint16_t)(((w1 & 0x003Fu) << 10) | (w2 & 0x03FFu));
                    if (bb == 0u) c->r[4] = c->r[7];
                    else if (bb == 1u) c->r[5] = c->r[7];
                    else if (bb == 2u) c->r[6] = c->r[7];
                    if (rr == 1u) c->ie = 1u;
                    else if (rr == 2u) c->ie = 0u;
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
            if (ext->stop_reason) break;
        }
    }
    return used;
}

/* =========================================================================
 * Native Atari 2600 (6507 + TIA + RIOT 6532 + 2K/4K/F8/F6/F4 Bankswitching)
 * ========================================================================= */
#define A2600_DOTS_PER_LINE   228u
#define A2600_HBLANK_DOTS     68u
#define A2600_VISIBLE_W       160u
#define A2600_VSTART_LINE     40u
#define A2600_VISIBLE_H       192u
#define A2600_LINES_PER_FRAME 262u

/* 128-color Atari 2600 NTSC (hue 0..15 x lum 0..7) -> 16-color U2600 palette */
static const uint8_t k_a2600_ntsc128_to_16[128] = {
    /* 0x0 Gray   */ 0,  1,  1,  1,  2,  2,  3,  3,
    /* 0x1 Gold   */ 4,  4,  4, 15,  5,  5,  5,  5,
    /* 0x2 Orange */ 4,  4,  4,  6,  6,  6,  5,  5,
    /* 0x3 RedOrg */ 4,  4,  7,  7,  6,  6,  6,  6,
    /* 0x4 Red    */ 7,  7,  7,  7,  7,  8,  8,  8,
    /* 0x5 Magent */ 9,  9,  9,  8,  8,  8,  8,  8,
    /* 0x6 Purple */ 10, 10,  9,  9,  9,  9,  8,  8,
    /* 0x7 Violet */ 10, 10, 10,  9,  9, 11, 11, 11,
    /* 0x8 Blue   */ 10, 10, 10, 10, 11, 11, 11, 11,
    /* 0x9 SkyBlu */ 10, 10, 10, 11, 11, 11, 12, 12,
    /* 0xA Cyan   */ 13, 13, 10, 12, 12, 12, 12, 12,
    /* 0xB BluGrn */ 13, 13, 13, 14, 14, 12, 12, 12,
    /* 0xC Green  */ 13, 13, 13, 13, 14, 14, 14, 14,
    /* 0xD YelGrn */ 13, 13, 13, 14, 14, 15, 15, 15,
    /* 0xE Olive  */ 4,  4,  4, 15, 15, 15,  5,  5,
    /* 0xF TanOrg */ 4,  4,  4,  6,  6, 15,  5,  5
};

typedef struct {
    uint8_t  audc;
    uint8_t  audf;
    uint8_t  audv;
    uint8_t  div_cnt;
    uint8_t  poly4;
    uint8_t  poly5;
    uint16_t poly9;
    uint8_t  div3;
    uint8_t  out_bit;
} a2600_aud_ch_t;

struct coproc_a2600_state_s {
    /* Cartridge backing */
    const uint8_t *rom;
    uint32_t       rom_sz;
    uint32_t       flash_base;
    int          (*flash_read_fn)(void *user, uint32_t offset, uint8_t *data, uint16_t len);
    void          *plat_user;
    uint8_t       *flash_buf;
    uint8_t        use_flash;
    uint8_t        mapper;      /* 0=2K, 1=4K, 2=F8(8K), 3=F6(16K), 4=F4(32K) */
    uint8_t        cur_bank;
    uint8_t        cached_bank;

    /* Bound framebuffer & audio sink */
    uint8_t       *fb_pixels;
    uint16_t       fb_w;
    uint16_t       fb_h;
    uint16_t       fb_stride;
    uint8_t        fb_4bpp;
    uint8_t        pad_fb;
    uint8_t       *fb_dirty_rows;
    void         (*audio_push_fn)(void *ctx, int16_t sample);
    void          *audio_ctx;

    /* RIOT 6532 (128 B RAM + ports + countdown timer) */
    uint8_t        ram[128];
    uint8_t        swcha_out;
    uint8_t        swacnt;
    uint8_t        swchb_out;
    uint8_t        swbcnt;
    uint8_t        timer_val;
    uint8_t        timint;
    uint8_t        timer_underflow;
    uint8_t        pad_riot;
    uint16_t       timer_interval;
    uint16_t       timer_sub;

    /* Host controller inputs (COPROC_CMD_CPU_MMIO pad0/pad1) */
    uint16_t       pad0;
    uint16_t       pad1;

    /* TIA beam & video state */
    uint16_t       dot;         /* 0..227 color clocks in current scanline */
    uint16_t       render_dot;  /* dots already rendered on current scanline */
    uint16_t       scanline;    /* 0..261 */
    uint8_t        wsync_halt;
    uint8_t        hmove_blank;
    uint8_t        vsync;
    uint8_t        vblank;
    uint8_t        inpt4_latch;
    uint8_t        inpt5_latch;

    /* TIA graphics registers */
    uint8_t        colup0, colup1, colupf, colubk;
    uint8_t        ctrlpf;
    uint8_t        pf0, pf1, pf2;
    uint8_t        grp0, grp1, grp0_old, grp1_old;
    uint8_t        refp0, refp1;
    uint8_t        nusiz0, nusiz1;
    uint8_t        vdelp0, vdelp1, vdelbl;
    uint8_t        enam0, enam1, enabl, enabl_old;
    uint8_t        resmp0, resmp1;
    int8_t         hmp0, hmp1, hmm0, hmm1, hmbl;
    uint8_t        pos_p0, pos_p1, pos_m0, pos_m1, pos_bl;

    /* 8 TIA collision registers ($00..$07) */
    uint8_t        cx[8];

    /* 2-channel TIA polynomial audio */
    a2600_aud_ch_t aud[2];
    int16_t        aud_half_s;
    uint8_t        aud_half_done;
    uint8_t        frame_count;

    /* Scratch current scanline pixel buffer (160 px -> 80 B packed 4bpp) */
    uint8_t        line_px[A2600_VISIBLE_W];
};

size_t coproc_a2600_state_size(void) {
    return sizeof(struct coproc_a2600_state_s);
}

static inline uint8_t a2600_color_map(uint8_t tia_col) {
    return k_a2600_ntsc128_to_16[(tia_col >> 1) & 0x7Fu];
}

static inline uint8_t a2600_wrap160(int32_t v) {
    v %= 160;
    if (v < 0) v += 160;
    return (uint8_t)v;
}

static uint8_t a2600_rom_rd(struct coproc_a2600_state_s *st, uint16_t off) {
    /* Bankswitch hotspots (F8 / F6 / F4) */
    if (st->mapper == 2u) {
        if (off == 0x0FF8u) st->cur_bank = 0u;
        else if (off == 0x0FF9u) st->cur_bank = 1u;
    } else if (st->mapper == 3u) {
        if (off >= 0x0FF6u && off <= 0x0FF9u) st->cur_bank = (uint8_t)(off - 0x0FF6u);
    } else if (st->mapper == 4u) {
        if (off >= 0x0FF4u && off <= 0x0FFBu) st->cur_bank = (uint8_t)(off - 0x0FF4u);
    }

    uint32_t bank_off = (st->mapper == 0u) ? (uint32_t)(off & 0x07FFu)
                                           : (uint32_t)(off & 0x0FFFu);
    if (st->use_flash) {
        if (!st->flash_buf || !st->flash_read_fn) return 0xFFu;
        if (st->cached_bank != st->cur_bank) {
            uint32_t foff = st->flash_base + (uint32_t)st->cur_bank * 4096u;
            uint16_t rd_len = (st->rom_sz < 4096u) ? (uint16_t)st->rom_sz : 4096u;
            if (st->flash_read_fn(st->plat_user, foff, st->flash_buf, rd_len) != 0)
                return 0xFFu;
            st->cached_bank = st->cur_bank;
        }
        return st->flash_buf[bank_off];
    }
    if (!st->rom || st->rom_sz == 0u) return 0xFFu;
    uint32_t idx = (uint32_t)st->cur_bank * 4096u + bank_off;
    if (idx >= st->rom_sz) idx %= st->rom_sz;
    return st->rom[idx];
}

static inline int a2600_pf_pixel(const struct coproc_a2600_state_s *st, uint8_t x) {
    uint8_t c = (uint8_t)(x >> 2); /* 0..39 */
    if (c >= 20u) {
        c = (st->ctrlpf & 1u) ? (uint8_t)(39u - c) : (uint8_t)(c - 20u);
    }
    if (c < 4u)  return (st->pf0 >> (c + 4u)) & 1u;
    if (c < 12u) return (st->pf1 >> (11u - c)) & 1u;
    return (st->pf2 >> (c - 12u)) & 1u;
}

static inline int a2600_player_pixel(uint8_t x, uint8_t pos, uint8_t grp,
                                     uint8_t nusiz, uint8_t refp) {
    if (!grp) return 0;
    int32_t d = (int32_t)x - (int32_t)pos;
    if (d < 0) d += 160;
    uint8_t mode = nusiz & 7u;
    uint8_t bit_idx;
    if (mode == 5u) {
        if (d >= 16) return 0;
        bit_idx = (uint8_t)(d >> 1);
    } else if (mode == 7u) {
        if (d >= 32) return 0;
        bit_idx = (uint8_t)(d >> 2);
    } else {
        uint8_t hit = 0u;
        if (d < 8) { bit_idx = (uint8_t)d; hit = 1u; }
        else if ((mode == 1u || mode == 3u) && d >= 16 && d < 24) { bit_idx = (uint8_t)(d - 16); hit = 1u; }
        else if ((mode == 2u || mode == 3u || mode == 6u) && d >= 32 && d < 40) { bit_idx = (uint8_t)(d - 32); hit = 1u; }
        else if ((mode == 4u || mode == 6u) && d >= 64 && d < 72) { bit_idx = (uint8_t)(d - 64); hit = 1u; }
        else bit_idx = 0u;
        if (!hit) return 0;
    }
    uint8_t sh = (refp & 8u) ? bit_idx : (uint8_t)(7u - bit_idx);
    return (grp >> sh) & 1u;
}

static inline int a2600_missile_pixel(uint8_t x, uint8_t pos, uint8_t enam,
                                      uint8_t resmp, uint8_t nusiz) {
    if (!(enam & 2u) || (resmp & 2u)) return 0;
    uint8_t w = (uint8_t)(1u << ((nusiz >> 4) & 3u));
    int32_t d = (int32_t)x - (int32_t)pos;
    if (d < 0) d += 160;
    uint8_t mode = nusiz & 7u;
    if (d < w) return 1;
    if ((mode == 1u || mode == 3u) && d >= 16 && d < (int32_t)(16u + w)) return 1;
    if ((mode == 2u || mode == 3u || mode == 6u) && d >= 32 && d < (int32_t)(32u + w)) return 1;
    if ((mode == 4u || mode == 6u) && d >= 64 && d < (int32_t)(64u + w)) return 1;
    return 0;
}

static inline int a2600_ball_pixel(const struct coproc_a2600_state_s *st, uint8_t x) {
    uint8_t en = (st->vdelbl & 1u) ? st->enabl_old : st->enabl;
    if (!(en & 2u)) return 0;
    uint8_t w = (uint8_t)(1u << ((st->ctrlpf >> 4) & 3u));
    int32_t d = (int32_t)x - (int32_t)st->pos_bl;
    if (d < 0) d += 160;
    return (d < w) ? 1 : 0;
}

static void a2600_render_span(struct coproc_a2600_state_s *st, uint16_t to_dot) {
    if (to_dot > A2600_DOTS_PER_LINE) to_dot = A2600_DOTS_PER_LINE;
    uint16_t from = st->render_dot;
    if (to_dot <= from) return;
    st->render_dot = to_dot;

    if (st->scanline < A2600_VSTART_LINE ||
        st->scanline >= (uint16_t)(A2600_VSTART_LINE + A2600_VISIBLE_H)) {
        return;
    }
    if (to_dot <= A2600_HBLANK_DOTS) return;
    uint16_t d0 = (from < A2600_HBLANK_DOTS) ? A2600_HBLANK_DOTS : from;
    uint8_t x0 = (uint8_t)(d0 - A2600_HBLANK_DOTS);
    uint8_t x1 = (uint8_t)(to_dot - A2600_HBLANK_DOTS);

    if (st->vblank & 2u) {
        memset(&st->line_px[x0], 0, (size_t)(x1 - x0));
        return;
    }

    uint8_t grp0 = (st->vdelp0 & 1u) ? st->grp0_old : st->grp0;
    uint8_t grp1 = (st->vdelp1 & 1u) ? st->grp1_old : st->grp1;
    uint8_t c_bk = a2600_color_map(st->colubk);
    uint8_t c_pf = a2600_color_map(st->colupf);
    uint8_t c_p0 = a2600_color_map(st->colup0);
    uint8_t c_p1 = a2600_color_map(st->colup1);
    uint8_t pf_pri = (st->ctrlpf & 4u) ? 1u : 0u;
    uint8_t score_mode = ((st->ctrlpf & 2u) && !pf_pri) ? 1u : 0u;

    for (uint8_t x = x0; x < x1; x++) {
        if (st->hmove_blank && x < 8u) {
            st->line_px[x] = 0u;
            continue;
        }
        int pf = a2600_pf_pixel(st, x);
        int bl = a2600_ball_pixel(st, x);
        int p0 = a2600_player_pixel(x, st->pos_p0, grp0, st->nusiz0, st->refp0);
        int p1 = a2600_player_pixel(x, st->pos_p1, grp1, st->nusiz1, st->refp1);
        int m0 = a2600_missile_pixel(x, st->pos_m0, st->enam0, st->resmp0, st->nusiz0);
        int m1 = a2600_missile_pixel(x, st->pos_m1, st->enam1, st->resmp1, st->nusiz1);

        /* Hardware collision latches */
        if (m0 && p1) st->cx[0] |= 0x80u;
        if (m0 && p0) st->cx[0] |= 0x40u;
        if (m1 && p0) st->cx[1] |= 0x80u;
        if (m1 && p1) st->cx[1] |= 0x40u;
        if (p0 && pf) st->cx[2] |= 0x80u;
        if (p0 && bl) st->cx[2] |= 0x40u;
        if (p1 && pf) st->cx[3] |= 0x80u;
        if (p1 && bl) st->cx[3] |= 0x40u;
        if (m0 && pf) st->cx[4] |= 0x80u;
        if (m0 && bl) st->cx[4] |= 0x40u;
        if (m1 && pf) st->cx[5] |= 0x80u;
        if (m1 && bl) st->cx[5] |= 0x40u;
        if (bl && pf) st->cx[6] |= 0x80u;
        if (p0 && p1) st->cx[7] |= 0x80u;
        if (m0 && m1) st->cx[7] |= 0x40u;

        uint8_t col;
        if (pf_pri) {
            if (pf || bl)      col = c_pf;
            else if (p0 || m0) col = c_p0;
            else if (p1 || m1) col = c_p1;
            else               col = c_bk;
        } else {
            if (p0 || m0)      col = c_p0;
            else if (p1 || m1) col = c_p1;
            else if (pf || bl) col = score_mode ? ((x < 80u) ? c_p0 : c_p1) : c_pf;
            else               col = c_bk;
        }
        st->line_px[x] = col;
    }
}

static void a2600_commit_scanline(struct coproc_a2600_state_s *st) {
    if (!st->fb_pixels) return;
    if (st->scanline < A2600_VSTART_LINE) return;
    uint16_t y = (uint16_t)(st->scanline - A2600_VSTART_LINE);
    if (y >= A2600_VISIBLE_H || y >= st->fb_h) return;

    if (st->fb_4bpp && st->fb_w >= A2600_VISIBLE_W) {
        uint8_t packed[A2600_VISIBLE_W / 2u];
        for (uint8_t i = 0; i < (A2600_VISIBLE_W / 2u); i++) {
            packed[i] = (uint8_t)((st->line_px[i * 2u] << 4) | (st->line_px[i * 2u + 1u] & 0x0Fu));
        }
        uint8_t *dst = st->fb_pixels + (uint32_t)y * st->fb_stride;
        if (memcmp(dst, packed, sizeof(packed)) != 0) {
            memcpy(dst, packed, sizeof(packed));
            if (st->fb_dirty_rows && y < 256u) {
                st->fb_dirty_rows[y >> 3] |= (uint8_t)(1u << (y & 7u));
            }
        }
    } else if (!st->fb_4bpp && st->fb_w >= A2600_VISIBLE_W) {
        uint8_t *dst = st->fb_pixels + (uint32_t)y * st->fb_w;
        if (memcmp(dst, st->line_px, A2600_VISIBLE_W) != 0) {
            memcpy(dst, st->line_px, A2600_VISIBLE_W);
            if (st->fb_dirty_rows && y < 256u) {
                st->fb_dirty_rows[y >> 3] |= (uint8_t)(1u << (y & 7u));
            }
        }
    }
}

/* Authentic Ron Fries / Stella 2-channel TIA polynomial audio tick (31.4 kHz) */
static int16_t a2600_tia_audio_step(struct coproc_a2600_state_s *st) {
    int32_t mix = 0;
    for (int i = 0; i < 2; i++) {
        a2600_aud_ch_t *ch = &st->aud[i];
        if (ch->div_cnt > 0u) {
            ch->div_cnt--;
        } else {
            ch->div_cnt = ch->audf;
            uint8_t c = ch->audc & 0x0Fu;
            /* Step 5-bit poly */
            uint8_t p5_out = ch->poly5 & 1u;
            uint8_t p5_fb = (uint8_t)((ch->poly5 ^ (ch->poly5 >> 2)) & 1u);
            ch->poly5 = (uint8_t)((ch->poly5 >> 1) | (p5_fb << 4));
            if (!ch->poly5) ch->poly5 = 0x1Fu;

            uint8_t clk = 1u;
            if (c == 2u || c == 6u || c == 10u || c == 14u) {
                clk = (ch->poly5 == 0x10u || ch->poly5 == 0x01u) ? 1u : 0u;
            } else if (c == 3u) {
                clk = p5_out;
            }
            if (c == 12u || c == 13u || c == 14u || c == 15u) {
                if (clk) {
                    if (++ch->div3 >= 3u) ch->div3 = 0u;
                    else clk = 0u;
                }
            }

            if (c == 0u || c == 11u) {
                ch->out_bit = 1u;
            } else if (clk) {
                if (c == 1u || c == 2u || c == 3u) {
                    uint8_t p4_fb = (uint8_t)((ch->poly4 ^ (ch->poly4 >> 1)) & 1u);
                    ch->out_bit = ch->poly4 & 1u;
                    ch->poly4 = (uint8_t)((ch->poly4 >> 1) | (p4_fb << 3));
                    if (!ch->poly4) ch->poly4 = 0x0Fu;
                } else if (c == 4u || c == 5u || c == 6u || c == 10u ||
                           c == 12u || c == 13u || c == 14u) {
                    ch->out_bit ^= 1u;
                } else if (c == 7u || c == 9u || c == 15u) {
                    ch->out_bit = p5_out;
                } else { /* c == 8: 9-bit LFSR white noise */
                    uint16_t p9_fb = (uint16_t)((ch->poly9 ^ (ch->poly9 >> 4)) & 1u);
                    ch->out_bit = (uint8_t)(ch->poly9 & 1u);
                    ch->poly9 = (uint16_t)((ch->poly9 >> 1) | (p9_fb << 8));
                    if (!ch->poly9) ch->poly9 = 0x1FFu;
                }
            }
        }
        uint8_t vol = ch->audv & 0x0Fu;
        if (vol) {
            mix += ch->out_bit ? (int32_t)vol : -(int32_t)vol;
        }
    }
    return (int16_t)(mix * 700);
}

static void a2600_riot_tick(struct coproc_a2600_state_s *st, uint32_t cpu_cyc) {
    uint32_t rem = cpu_cyc;
    while (rem > 0u) {
        if (st->timer_underflow) {
            if (rem >= (uint32_t)st->timer_val + 1u) {
                rem -= (uint32_t)st->timer_val + 1u;
                st->timer_val = 0xFFu;
            } else {
                st->timer_val = (uint8_t)(st->timer_val - rem);
                rem = 0u;
            }
        } else {
            uint16_t need = (uint16_t)(st->timer_sub + 1u);
            if (rem < need) {
                st->timer_sub = (uint16_t)(st->timer_sub - rem);
                rem = 0u;
            } else {
                rem -= need;
                st->timer_sub = (uint16_t)(st->timer_interval - 1u);
                if (st->timer_val == 0u) {
                    st->timer_val = 0xFFu;
                    st->timer_underflow = 1u;
                    st->timint |= 0x80u;
                } else {
                    st->timer_val--;
                }
            }
        }
    }
}

static void a2600_advance_dots(struct coproc_a2600_state_s *st, uint32_t dots) {
    while (dots > 0u) {
        uint16_t to_eol = (uint16_t)(A2600_DOTS_PER_LINE - st->dot);
        uint16_t step = (dots < to_eol) ? (uint16_t)dots : to_eol;
        st->dot = (uint16_t)(st->dot + step);
        dots -= step;

        if (!st->aud_half_done && st->dot >= (A2600_DOTS_PER_LINE / 2u)) {
            st->aud_half_s = a2600_tia_audio_step(st);
            st->aud_half_done = 1u;
        }
        if (st->dot >= A2600_DOTS_PER_LINE) {
            a2600_render_span(st, A2600_DOTS_PER_LINE);
            a2600_commit_scanline(st);
            int16_t s1 = a2600_tia_audio_step(st);
            if (st->audio_push_fn) {
                int16_t avg = (int16_t)(((int32_t)st->aud_half_s + (int32_t)s1) >> 1);
                st->audio_push_fn(st->audio_ctx, avg);
            }
            st->dot = 0u;
            st->render_dot = 0u;
            st->hmove_blank = 0u;
            st->aud_half_done = 0u;
            st->scanline++;
            if (st->scanline >= A2600_LINES_PER_FRAME) {
                st->scanline = 0u;
                st->frame_count++;
            }
        }
    }
}

uint32_t coproc_a2600_tick(struct coproc_a2600_state_s *st, uint32_t cpu_cyc) {
    a2600_riot_tick(st, cpu_cyc);
    a2600_advance_dots(st, cpu_cyc * 3u);
    uint32_t stall_cyc = 0u;
    if (st->wsync_halt) {
        st->wsync_halt = 0u;
        if (st->dot > 0u) {
            uint16_t rem_dots = (uint16_t)(A2600_DOTS_PER_LINE - st->dot);
            stall_cyc = (uint32_t)((rem_dots + 2u) / 3u);
            a2600_riot_tick(st, stall_cyc);
            a2600_advance_dots(st, rem_dots);
        }
    }
    return stall_cyc;
}

void coproc_a2600_init(struct coproc_a2600_state_s *st,
                       const uint8_t *rom, uint32_t rom_sz,
                       int use_flash, uint32_t flash_base,
                       int (*flash_read_fn)(void *user, uint32_t offset, uint8_t *data, uint16_t len),
                       void *plat_user, uint8_t *flash_buf) {
    memset(st, 0, sizeof(*st));
    st->rom = rom;
    st->rom_sz = rom_sz;
    st->use_flash = use_flash ? 1u : 0u;
    st->flash_base = flash_base;
    st->flash_read_fn = flash_read_fn;
    st->plat_user = plat_user;
    st->flash_buf = flash_buf;
    st->cached_bank = 0xFFu;

    if (rom_sz <= 2048u)       st->mapper = 0u; /* 2K */
    else if (rom_sz <= 4096u)  st->mapper = 1u; /* 4K */
    else if (rom_sz <= 8192u)  st->mapper = 2u; /* F8 (8K) */
    else if (rom_sz <= 16384u) st->mapper = 3u; /* F6 (16K) */
    else                       st->mapper = 4u; /* F4 (32K) */

    st->timer_interval = 1024u;
    st->timer_sub = 1023u;
    st->inpt4_latch = 0x80u;
    st->inpt5_latch = 0x80u;
    for (int i = 0; i < 2; i++) {
        st->aud[i].poly4 = 0x0Fu;
        st->aud[i].poly5 = 0x1Fu;
        st->aud[i].poly9 = 0x1FFu;
    }
}

void coproc_a2600_bind_io(struct coproc_a2600_state_s *st,
                          uint8_t *fb_pixels, uint16_t fb_w, uint16_t fb_h,
                          uint16_t fb_stride, uint8_t fb_4bpp, uint8_t *fb_dirty_rows,
                          void (*audio_push_fn)(void *ctx, int16_t sample), void *audio_ctx) {
    st->fb_pixels = fb_pixels;
    st->fb_w = fb_w;
    st->fb_h = fb_h;
    st->fb_stride = fb_stride;
    st->fb_4bpp = fb_4bpp;
    st->fb_dirty_rows = fb_dirty_rows;
    st->audio_push_fn = audio_push_fn;
    st->audio_ctx = audio_ctx;
}

void coproc_a2600_set_inputs(struct coproc_a2600_state_s *st, uint16_t pad0, uint16_t pad1) {
    st->pad0 = pad0;
    st->pad1 = pad1;
    if (st->vblank & 0x40u) {
        if (pad0 & 0x10u) st->inpt4_latch = 0x00u;
        if (pad1 & 0x10u) st->inpt5_latch = 0x00u;
    }
}

void coproc_a2600_finish_step(struct coproc_a2600_state_s *st, coproc_mmio_t *mmio) {
    if (!mmio) return;
    uint8_t dmin = 0xFFu, dmax = 0u, dcnt = 0u;
    if (st->fb_dirty_rows) {
        uint16_t max_h = (st->fb_h < A2600_VISIBLE_H) ? st->fb_h : A2600_VISIBLE_H;
        for (uint16_t y = 0; y < max_h; y++) {
            if (st->fb_dirty_rows[y >> 3] & (uint8_t)(1u << (y & 7u))) {
                if (dmin == 0xFFu) dmin = (uint8_t)y;
                dmax = (uint8_t)y;
                dcnt++;
            }
        }
    }
    mmio->sfx_fifo[0] = dmin;
    mmio->sfx_fifo[1] = dmax;
    mmio->sfx_fifo[2] = dcnt;
    mmio->sfx_fifo[3] = st->frame_count;
    mmio->sfx_count = 4u;
}

uint8_t coproc_a2600_bus_rd(struct coproc_a2600_state_s *st, uint16_t addr) {
    uint16_t a = addr & 0x1FFFu;
    if (a & 0x1000u) {
        return a2600_rom_rd(st, (uint16_t)(a & 0x0FFFu));
    }
    if (!(a & 0x0080u)) {
        /* TIA read ($00..$0F mirrored) */
        uint8_t reg = (uint8_t)(a & 0x0Fu);
        if (reg < 8u) {
            a2600_render_span(st, (uint16_t)(st->dot + 9u));
            return st->cx[reg];
        }
        if (reg == 0x0Cu) {
            uint8_t live = (st->pad0 & 0x10u) ? 0x00u : 0x80u;
            if (st->vblank & 0x40u) {
                if (!live) st->inpt4_latch = 0x00u;
                return st->inpt4_latch;
            }
            return live;
        }
        if (reg == 0x0Du) {
            uint8_t live = (st->pad1 & 0x10u) ? 0x00u : 0x80u;
            if (st->vblank & 0x40u) {
                if (!live) st->inpt5_latch = 0x00u;
                return st->inpt5_latch;
            }
            return live;
        }
        return 0x00u;
    }
    if (!(a & 0x0200u)) {
        return st->ram[a & 0x7Fu];
    }
    uint8_t reg = (uint8_t)(a & 0x07u);
    if (reg == 0u) {
        uint8_t in = 0xFFu;
        if (st->pad0 & 0x01u) in &= (uint8_t)~0x10u; /* P0 Up */
        if (st->pad0 & 0x02u) in &= (uint8_t)~0x20u; /* P0 Down */
        if (st->pad0 & 0x04u) in &= (uint8_t)~0x40u; /* P0 Left */
        if (st->pad0 & 0x08u) in &= (uint8_t)~0x80u; /* P0 Right */
        if (st->pad1 & 0x01u) in &= (uint8_t)~0x01u; /* P1 Up */
        if (st->pad1 & 0x02u) in &= (uint8_t)~0x02u; /* P1 Down */
        if (st->pad1 & 0x04u) in &= (uint8_t)~0x04u; /* P1 Left */
        if (st->pad1 & 0x08u) in &= (uint8_t)~0x08u; /* P1 Right */
        return (uint8_t)((in & (uint8_t)~st->swacnt) | (st->swcha_out & st->swacnt));
    }
    if (reg == 1u) return st->swacnt;
    if (reg == 2u) {
        uint8_t in = 0x3Fu;
        if (st->pad0 & 0x0100u) in &= (uint8_t)~0x01u; /* Reset */
        if (st->pad0 & 0x0200u) in &= (uint8_t)~0x02u; /* Select */
        if (st->pad0 & 0x0400u) in &= (uint8_t)~0x08u; /* B&W */
        if (st->pad0 & 0x0800u) in |= 0x40u;           /* P0 Diff A */
        if (st->pad0 & 0x1000u) in |= 0x80u;           /* P1 Diff A */
        return (uint8_t)((in & (uint8_t)~st->swbcnt) | (st->swchb_out & st->swbcnt));
    }
    if (reg == 3u) return st->swbcnt;
    if (reg == 4u || reg == 6u) {
        st->timint &= (uint8_t)~0x80u;
        return st->timer_val;
    }
    uint8_t rv = st->timint;
    st->timint &= (uint8_t)~0x40u;
    return rv;
}

void coproc_a2600_bus_wr(struct coproc_a2600_state_s *st, uint16_t addr, uint8_t val) {
    uint16_t a = addr & 0x1FFFu;
    if (a & 0x1000u) {
        (void)a2600_rom_rd(st, (uint16_t)(a & 0x0FFFu));
        return;
    }
    if (!(a & 0x0080u)) {
        uint8_t reg = (uint8_t)(a & 0x3Fu);
        uint16_t eff_dot = (uint16_t)(st->dot + 9u);
        if (reg != 0x02u && reg != 0x2Cu) {
            a2600_render_span(st, eff_dot);
        }
        switch (reg) {
            case 0x00u: /* VSYNC */
                if ((st->vsync & 2u) && !(val & 2u)) {
                    st->scanline = 3u;
                    st->frame_count++;
                }
                st->vsync = val;
                break;
            case 0x01u: /* VBLANK */
                if (!(st->vblank & 0x40u) && (val & 0x40u)) {
                    st->inpt4_latch = (st->pad0 & 0x10u) ? 0x00u : 0x80u;
                    st->inpt5_latch = (st->pad1 & 0x10u) ? 0x00u : 0x80u;
                }
                st->vblank = val;
                break;
            case 0x02u: st->wsync_halt = 1u; break;
            case 0x04u: st->nusiz0 = val; break;
            case 0x05u: st->nusiz1 = val; break;
            case 0x06u: st->colup0 = val; break;
            case 0x07u: st->colup1 = val; break;
            case 0x08u: st->colupf = val; break;
            case 0x09u: st->colubk = val; break;
            case 0x0Au: st->ctrlpf = val; break;
            case 0x0Bu: st->refp0  = val; break;
            case 0x0Cu: st->refp1  = val; break;
            case 0x0Du: st->pf0    = val; break;
            case 0x0Eu: st->pf1    = val; break;
            case 0x0Fu: st->pf2    = val; break;
            case 0x10u:
                st->pos_p0 = (eff_dot < A2600_HBLANK_DOTS)
                           ? 3u : a2600_wrap160((int32_t)(eff_dot - A2600_HBLANK_DOTS) + 5);
                break;
            case 0x11u:
                st->pos_p1 = (eff_dot < A2600_HBLANK_DOTS)
                           ? 3u : a2600_wrap160((int32_t)(eff_dot - A2600_HBLANK_DOTS) + 5);
                break;
            case 0x12u:
                st->pos_m0 = (eff_dot < A2600_HBLANK_DOTS)
                           ? 2u : a2600_wrap160((int32_t)(eff_dot - A2600_HBLANK_DOTS) + 4);
                break;
            case 0x13u:
                st->pos_m1 = (eff_dot < A2600_HBLANK_DOTS)
                           ? 2u : a2600_wrap160((int32_t)(eff_dot - A2600_HBLANK_DOTS) + 4);
                break;
            case 0x14u:
                st->pos_bl = (eff_dot < A2600_HBLANK_DOTS)
                           ? 2u : a2600_wrap160((int32_t)(eff_dot - A2600_HBLANK_DOTS) + 4);
                break;
            case 0x15u: st->aud[0].audc = val & 0x0Fu; break;
            case 0x16u: st->aud[1].audc = val & 0x0Fu; break;
            case 0x17u: st->aud[0].audf = val & 0x1Fu; break;
            case 0x18u: st->aud[1].audf = val & 0x1Fu; break;
            case 0x19u: st->aud[0].audv = val & 0x0Fu; break;
            case 0x1Au: st->aud[1].audv = val & 0x0Fu; break;
            case 0x1Bu: st->grp0 = val; st->grp1_old = st->grp1; break;
            case 0x1Cu: st->grp1 = val; st->grp0_old = st->grp0; st->enabl_old = st->enabl; break;
            case 0x1Du: st->enam0 = val; break;
            case 0x1Eu: st->enam1 = val; break;
            case 0x1Fu: st->enabl = val; break;
            case 0x20u: st->hmp0 = (int8_t)(val & 0xF0u) >> 4; break;
            case 0x21u: st->hmp1 = (int8_t)(val & 0xF0u) >> 4; break;
            case 0x22u: st->hmm0 = (int8_t)(val & 0xF0u) >> 4; break;
            case 0x23u: st->hmm1 = (int8_t)(val & 0xF0u) >> 4; break;
            case 0x24u: st->hmbl = (int8_t)(val & 0xF0u) >> 4; break;
            case 0x25u: st->vdelp0 = val; break;
            case 0x26u: st->vdelp1 = val; break;
            case 0x27u: st->vdelbl = val; break;
            case 0x28u:
                st->resmp0 = val;
                if (val & 2u) {
                    uint8_t m = st->nusiz0 & 7u;
                    uint8_t off = (m == 5u) ? 6u : (m == 7u ? 10u : 3u);
                    st->pos_m0 = a2600_wrap160((int32_t)st->pos_p0 + off);
                }
                break;
            case 0x29u:
                st->resmp1 = val;
                if (val & 2u) {
                    uint8_t m = st->nusiz1 & 7u;
                    uint8_t off = (m == 5u) ? 6u : (m == 7u ? 10u : 3u);
                    st->pos_m1 = a2600_wrap160((int32_t)st->pos_p1 + off);
                }
                break;
            case 0x2Au: /* HMOVE */
                st->pos_p0 = a2600_wrap160((int32_t)st->pos_p0 - st->hmp0);
                st->pos_p1 = a2600_wrap160((int32_t)st->pos_p1 - st->hmp1);
                if (!(st->resmp0 & 2u)) st->pos_m0 = a2600_wrap160((int32_t)st->pos_m0 - st->hmm0);
                if (!(st->resmp1 & 2u)) st->pos_m1 = a2600_wrap160((int32_t)st->pos_m1 - st->hmm1);
                st->pos_bl = a2600_wrap160((int32_t)st->pos_bl - st->hmbl);
                if (st->dot < A2600_HBLANK_DOTS) st->hmove_blank = 1u;
                break;
            case 0x2Bu:
                st->hmp0 = st->hmp1 = st->hmm0 = st->hmm1 = st->hmbl = 0;
                break;
            case 0x2Cu:
                memset(st->cx, 0, sizeof(st->cx));
                break;
            default:
                break;
        }
        return;
    }
    if (!(a & 0x0200u)) {
        st->ram[a & 0x7Fu] = val;
        return;
    }
    if (a & 0x10u) {
        static const uint16_t k_riot_intv[4] = { 1u, 8u, 64u, 1024u };
        st->timer_interval = k_riot_intv[a & 3u];
        st->timer_val = val;
        st->timer_sub = 0u;
        st->timer_underflow = 0u;
        st->timint &= (uint8_t)~0x80u;
    } else {
        uint8_t reg = (uint8_t)(a & 0x03u);
        if (reg == 0u)      st->swcha_out = val;
        else if (reg == 1u) st->swacnt = val;
        else if (reg == 2u) st->swchb_out = val;
        else                st->swbcnt = val;
    }
}
