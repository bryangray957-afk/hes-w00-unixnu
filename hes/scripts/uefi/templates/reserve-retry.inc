for (UINTN AttemptPool=0; AttemptPool<2; ++AttemptPool) {
        mPoolSize = AttemptPool ? HES116_SIZE : 0x80000ULL;
        Bytes = Capacity;
        Scan = gBS->GetMemoryMap (&Bytes, Map, &TempKey, &Step, &TempVersion);
        if (EFI_ERROR (Scan) || Bytes>Capacity) { Status=EFI_LOAD_ERROR; goto Fail; }
        