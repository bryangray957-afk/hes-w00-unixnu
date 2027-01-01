// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef ARMCPU_IRQ_H
#define ARMCPU_IRQ_H

#include <stdint.h>

#define ARMCPU_INTID_MAX 0xffffffU
#define ARMCPU_LPI_FIRST 8192U
#define ARMCPU_LPI_ROUTES 64U

enum armcpu_irq_kind {
  ArmcpuIrqInvalid, ArmcpuIrqPrivate, ArmcpuIrqSpi, ArmcpuIrqSpecial,
  ArmcpuIrqExtended, ArmcpuIrqLpi
};
enum armcpu_lpi_result {
  ArmcpuLpiOk, ArmcpuLpiBadArgument, ArmcpuLpiDuplicate, ArmcpuLpiFull
};
typedef void (*armcpu_irq_handler) (void *);

struct armcpu_lpi_route {
  uint32_t intid;
  armcpu_irq_handler handler;
  void *context;
  uint64_t count;
};
struct armcpu_lpi_table {
  uint32_t used;
  struct armcpu_lpi_route routes[ARMCPU_LPI_ROUTES];
};

#ifdef __cplusplus
extern "C" {
#endif
enum armcpu_irq_kind armcpu_irq_classify (uint32_t intid);
// Special and reserved INTIDs must not be written to EOIR.
int armcpu_irq_needs_eoi (uint32_t intid);

// Zero-initialize once, before publication. The caller serializes writers.
// Published routes are immutable until platform shutdown: there is no detach,
// replacement or slot reuse. Table, code and contexts have kernel lifetime.
// This only registers a software route. It does not allocate an LPI, configure
// ITS/redistributor tables, prove ownership or enable any hardware.
enum armcpu_lpi_result armcpu_lpi_route_add (struct armcpu_lpi_table *, uint32_t,
                                            armcpu_irq_handler, void *);
// IRQ-side reads have no locks or allocations and never index by an INTID.
int armcpu_lpi_route_dispatch (struct armcpu_lpi_table *, uint32_t);
uint64_t armcpu_lpi_route_count (const struct armcpu_lpi_table *, uint32_t);
uint32_t armcpu_lpi_route_used (const struct armcpu_lpi_table *);
#ifdef __cplusplus
}
#endif
#endif
