
  if (EFI_ERROR (Status)) {
    gBS->CloseEvent (Timer);
    return Config->DefaultIndex;
  }