  if (Release139[0]==0x13908 && Usb135[1]==0x4FFFF && Cb136[1]==0x8FF10) {
    UINT32 Modes183;
    UINT32 V183 = HesRetained183 (gFreed183,&Modes183);
    UINT32 R183[4] = {0x52000000U | V183, ~(0x52000000U | V183),Modes183,~Modes183};
    BuildGuidDataHob (&mRetained183Guid,R183,sizeof (R183));
  }
