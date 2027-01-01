  if (FbLength >= (UINT64)FB_WIDTH * FB_HEIGHT * FB_BPP + sizeof (EFI_FRAME_BUFFER_POSITION)) {
    EFI_FRAME_BUFFER_POSITION *Pos;
    EFI_FRAME_BUFFER_POSITION Max;
    GetFbPositions (FbBase, FbLength, GetFontScale (), &Pos, &Max);
    if (Pos->XPos >= Max.XPos || Pos->YPos >= Max.YPos) {
      Pos->XPos = 0;
      Pos->YPos = 2;
    }
    if (NumberOfBytes >= 6 && CompareMem (Buffer, "ASSERT", 6) == 0) {
      Pos->XPos = 0;
      Pos->YPos = 4;
      ZeroMem ((UINT8 *)(UINTN)FbBase + 108 * FB_WIDTH * FB_BPP, 540 * FB_WIDTH * FB_BPP);
      CONST CHAR8 *Tag = "HES-W00 D45";
      while (*Tag != 0) {
        WriteFrameBuffer (FbBase, FbLength, (UINT8)*Tag++);
      }
      Pos->XPos = 0;
      Pos->YPos = 6;
    }
  } else {
    if (InterruptState) { ArmEnableInterrupts (); }
    return 0;
  }
