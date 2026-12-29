//
// Copyright (c) 2011 - 2025, Arm Limited. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
//

#include <AsmMacroLib.h>

#include <Library/ArmLib.h>

.set CTRL_SPAN_BIT, BIT23

ASM_FUNC (_ModuleEntryPoint)
  mov   x19, x0
  mov   x20, x2
  mov   x21, x3

  bl    ASM_PFX (PlatformAssemblyInitialize)

  EL1_OR_EL2 (x0)
1:mrs   x0, sctlr_el1
  orr   x0, x0, #CTRL_SPAN_BIT
  msr   sctlr_el1, x0
2:nop

  bl    ASM_PFX (ArmEnableVFP)

  EL1_OR_EL2 (x0)
1:bl    ASM_PFX (SetupExceptionLevel1)
  b     ASM_PFX (MainEntryPoint)
2:bl    ASM_PFX (SetupExceptionLevel2)
  b     ASM_PFX (MainEntryPoint)

ASM_PFX (MainEntryPoint):
  MOV64 (x0, FixedPcdGet64 (PcdCPUCoresStackBase))
  MOV32 (x1, FixedPcdGet32 (PcdCPUCorePrimaryStackSize))

  add   x2, x0, x1
  mov   sp, x2

  mov   x3, xzr
0:stp   x3, x3, [x0], #16
  cmp   x0, x2
  b.lt  0b

  ldr   x4, =ASM_PFX (SecEntry)
  mov   x0, x19
  mov   x1, x20
  mov   x2, x21
  mov   x29, xzr
  blr   x4

  b     .
