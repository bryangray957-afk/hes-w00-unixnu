    // No boot services between the accepted memory map and handoff.
    if (Held116 && HesRange116 (Map, MapSize, Stride, Address, WindowSize,
                                Queue116, Held116) != Held116) {
      if (Attempt == 0) { Status = EFI_LOAD_ERROR; goto Fail; }
      CpuDeadLoop ();
    }
