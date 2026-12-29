##
#  Honor WIN Tablet (HES-W00 / hes-w00, SM8850P)
#  Clean-room, zero-storage-driver, zero-Qualcomm-blob Phase-1 UEFI package.
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME                  = hes-w00
  PLATFORM_GUID                  = 481911D3-806F-4098-A544-45D76C0ABD37
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/hes-w00Pkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = hes-w00Pkg/hes-w00.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0
  ENABLE_UFS_DXE                 = 0

!ifndef HES_PHASE
  DEFINE HES_PHASE               = 1
!endif

  # 2 = SM8850P (CanoeP v2)
  SOC_TYPE                       = 2

!include KaanapaliPkg/KaanapaliPkg.dsc.inc

[PcdsFixedAtBuild]
  # DDR Memory
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  # UEFI Stack (verified from HES-W00 xbl_config_a: 0xC6E0D000, size 0x40000)
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xC6E0D000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  # SMBIOS
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Honor"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"WIN Tablet"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"hes-w00"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"HES-W00"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"HES-LGRP11"

  # Simple Frame Buffer (HES-W00 1440x2304 OLED command mode + Display_Reserved 0xFC800000)
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1440
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|2304
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32

  # Platform PEI
  gQcomPkgTokenSpaceGuid.PcdPlatformType|"LA"

[LibraryClasses]
  # Board Libraries
  PlatformSecLib|SiliciumNullPkg/Library/PlatformSecLibNull/PlatformSecLibNull.inf
  MemoryMapLib|hes-w00Pkg/Library/MemoryMapLib/MemoryMapLib.inf
  ConfigurationMapLib|hes-w00Pkg/Library/ConfigurationMapLib/ConfigurationMapLib.inf

  # UniXNU / DarwinBoot Libraries
  UniXNULib|UniXNUPkg/Library/UniXNULib/UniXNULib.inf
  FdtLib|MdePkg/Library/BaseFdtLib/BaseFdtLib.inf
  HobLib|MdePkg/Library/DxeHobLib/DxeHobLib.inf

[Components]
  # Custom SEC (preserves incoming ABL FDT x0 -> mEntryArgHobGuid)
  hes-w00Pkg/Sec/Sec.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaCustomDecompressLib.inf
  }

  # Pure open-source hardware buttons -> SimpleTextInput(Ex) ConIn
  hes-w00Pkg/Drivers/HesButtonsDxe/HesButtonsDxe.inf

!if $(HES_PHASE) == 1
  # Phase-1 FV-embedded FAT16 menu ramdisk block device (read-only, no UFS)
  hes-w00Pkg/Drivers/HesRamDiskDxe/HesRamDiskDxe.inf
!else
  # Phase-2 RAM-passed payload (raw FAT32 or UNXNFAT1) block device (read-only, no UFS)
  hes-w00Pkg/Drivers/HesPayloadDxe/HesPayloadDxe.inf {
    <LibraryClasses>
      ExtractGuidedSectionLib|MdePkg/Library/DxeExtractGuidedSectionLib/DxeExtractGuidedSectionLib.inf
      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaCustomDecompressLib.inf
  }
!endif

  # UniXNU Boot Manager + RamDisk + DarwinBoot
  UniXNUPkg/Application/UniXNU/UniXNU.inf
  UniXNUPkg/Driver/UniXNUDxe/UniXNUDxe.inf
  UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf
  DarwinBootPkg/Driver/DarwinBoot.inf {
    <LibraryClasses>
      ExtractGuidedSectionLib|MdePkg/Library/DxeExtractGuidedSectionLib/DxeExtractGuidedSectionLib.inf
      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaCustomDecompressLib.inf
  }
