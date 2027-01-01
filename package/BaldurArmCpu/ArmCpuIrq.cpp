// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ArmCpuIrq.h"

static_assert (__atomic_always_lock_free (sizeof (uint32_t), nullptr), "IRQ atomic32");
static_assert (__atomic_always_lock_free (sizeof (uint64_t), nullptr), "IRQ atomic64");

extern "C" enum armcpu_irq_kind armcpu_irq_classify (uint32_t intid)
{
  if (intid < 32U) { return ArmcpuIrqPrivate; }
  if (intid < 1020U) { return ArmcpuIrqSpi; }
  if (intid < 1024U) { return ArmcpuIrqSpecial; }
  if ((intid >= 1056U && intid <= 1119U) || (intid >= 4096U && intid <= 5119U)) {
    return ArmcpuIrqExtended; // GICv3.1 EPPI/ESPI: valid, not routed here.
  }
  if (intid >= ARMCPU_LPI_FIRST && intid <= ARMCPU_INTID_MAX) { return ArmcpuIrqLpi; }
  return ArmcpuIrqInvalid;
}

extern "C" int armcpu_irq_needs_eoi (uint32_t intid)
{
  const auto kind = armcpu_irq_classify (intid);
  return kind != ArmcpuIrqInvalid && kind != ArmcpuIrqSpecial;
}

extern "C" uint32_t armcpu_lpi_route_used (const armcpu_lpi_table *table)
{
  return table ? __atomic_load_n (&table->used, __ATOMIC_ACQUIRE) : 0U;
}

extern "C" enum armcpu_lpi_result armcpu_lpi_route_add (armcpu_lpi_table *table, uint32_t intid,
                                                        armcpu_irq_handler handler, void *context)
{
  if (!table || !handler || armcpu_irq_classify (intid) != ArmcpuIrqLpi) { return ArmcpuLpiBadArgument; }
  const uint32_t used = armcpu_lpi_route_used (table);
  for (uint32_t i = 0; i < used; ++i) {
    if (table->routes[i].intid == intid) { return ArmcpuLpiDuplicate; }
  }
  if (used >= ARMCPU_LPI_ROUTES) { return ArmcpuLpiFull; }
  // No reader can see this slot until used is published. Existing slots never
  // change except for their atomic counters, including during later appends.
  table->routes[used] = {intid, handler, context, 0};
  __atomic_store_n (&table->used, used + 1U, __ATOMIC_RELEASE);
  return ArmcpuLpiOk;
}

extern "C" int armcpu_lpi_route_dispatch (armcpu_lpi_table *table, uint32_t intid)
{
  if (armcpu_irq_classify (intid) != ArmcpuIrqLpi) { return 0; }
  const uint32_t used = armcpu_lpi_route_used (table);
  for (uint32_t i = 0; i < used; ++i) {
    auto &route = table->routes[i];
    if (route.intid != intid) { continue; }
    __atomic_fetch_add (&route.count, 1ULL, __ATOMIC_RELAXED);
    route.handler (route.context);
    return 1;
  }
  return 0;
}

extern "C" uint64_t armcpu_lpi_route_count (const armcpu_lpi_table *table, uint32_t intid)
{
  if (armcpu_irq_classify (intid) != ArmcpuIrqLpi) { return 0; }
  const uint32_t used = armcpu_lpi_route_used (table);
  for (uint32_t i = 0; i < used; ++i) {
    const auto &route = table->routes[i];
    if (route.intid == intid) { return __atomic_load_n (&route.count, __ATOMIC_RELAXED); }
  }
  return 0;
}
