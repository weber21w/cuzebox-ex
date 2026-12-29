/* Optional host-side diagnostics. Never part of emulated machine state. */
#ifndef DIAGNOSTICS_H
#define DIAGNOSTICS_H
#include "types.h"
enum {
 DIAG_SPI_COLLISION=0, DIAG_SPI_UNREAD, DIAG_UART_OVERRUN,
 DIAG_STACK_IRQ, DIAG_SYNC, DIAG_WATCHDOG, DIAG_GUARD,
 DIAG_REPLAY, DIAG_ASSERT, DIAG_SPI_IRQ, DIAG_STACK_FLOOR,
 DIAG_SPI_DUAL_CS, DIAG_OPEN_DRAIN_HIGH, DIAG_MOUSE_TIMING, DIAG_ESP_LEAK,
 DIAG_KIND_COUNT
};
#ifdef ENABLE_DEBUGGER
extern boole diagnostics_gate;
extern boole diagnostics_recording;
void diagnostics_enable(boole enable);
boole diagnostics_enabled(void);
void diagnostics_event(unsigned kind, unsigned detail);
void diagnostics_instruction(unsigned pc);
/* Lowest-SP probe; shares diagnostics_gate, so it costs nothing while off. */
void diagnostics_stack_probe(boole reset,boole enable);
void diagnostics_stack_probe_json(char *reply,unsigned capacity);
/* Stack floor: SP below floor (inside interrupts too) records a hit, raises
** stack_below_floor and, with brk, pauses. floor 0 turns it off. */
void diagnostics_stack_floor(unsigned floor,boole brk);
/* Interrupt entry/exit and SPDR writes, for spi_interrupt_mid_transfer: an
** interrupt that writes SPDR while the code it interrupted had a transfer in
** flight or SPI RAM selected. */
void diagnostics_irq_enter(unsigned interrupted_pc,boole spi_in_flight);
void diagnostics_irq_exit(void);
void diagnostics_spi_write(void);
void diagnostics_spi_complete(void);
void diagnostics_spi_read(void);
void diagnostics_sync(unsigned cycle);
void diagnostics_input(unsigned port,unsigned slot,uint64_t packet,unsigned bits);
void diagnostics_machine_changed(void);
void diagnostics_peripheral_reset(void);
void diagnostics_service(void);
boole diagnostics_pending(void);
boole diagnostics_arm(char const *directory);
void diagnostics_disarm(void);
char const *diagnostics_status(void);
char const *diagnostics_last_warning(void);
void diagnostics_command(char *args,char *reply,unsigned capacity);
#define DIAGNOSTIC(kind,detail) do { if(diagnostics_gate) diagnostics_event(kind,detail); } while(0)
#define DIAG_CALL(call) do { if(diagnostics_gate) { call; } } while(0)
#else
#define DIAGNOSTIC(kind,detail) ((void)0)
#define DIAG_CALL(call) ((void)0)
#endif
#endif
