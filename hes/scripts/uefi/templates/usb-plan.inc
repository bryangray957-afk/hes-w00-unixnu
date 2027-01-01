
  // HES software reservation request only. No SMMU writes or ownership grant.
  if (Release139[0] == 0x13908 && Usb135[0] == 0x80303 && Usb135[1] == 0x4FFFF &&
      Cb136[0] == 0x80010 && Cb136[1] == 0x8FF10) {
    UINT32 Plan153[4] = {0x15000000, 0x40, 3, 0x13908};
    BuildGuidDataHob (&mPlan153Guid, Plan153, sizeof (Plan153));
  }