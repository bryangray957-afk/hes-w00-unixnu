PublishInitrd (VOID)
{
  EFI_STATUS Status;
  EFI_HANDLE Handle;
  UINT64 Start = 0xAB000000;
  UINT64 End = 0xAD600000;
  if (CompareMem ((CONST VOID *)(UINTN)Start, "HESLZMA1", 8) != 0) {
    return;
  }
