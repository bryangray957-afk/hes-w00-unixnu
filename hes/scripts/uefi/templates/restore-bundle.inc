  STATIC CONST UINT8 HesRestoreBundle[] = {
%s
  };
  if (Size == sizeof (HesRestoreBundle) &&
      CompareMem (Data, HesRestoreBundle, Size) == 0) {
    return TRUE;
  }
