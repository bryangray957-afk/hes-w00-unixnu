# Honor Wi-Fi firmware pairing

Offline review of the device's original CNSS module located the common revision source used by both main and helper firmware selection. After verifying the PCIe endpoint and BAR forwarding, CNSS reads SOC_HW_VERSION at BAR0 + 0x224. Its saved selection field is bits 11:8. An all-ones read is rejected. The live value on this tablet has not yet been observed in this macOS bring-up. This is a field-decoding result, not evidence that the tablet should select revision 2.

HesHonorWifiFirmware decodes that field and loads one complete original-name bundle from the existing addon cache: selector 2 chooses amss20.bin with phy_ucode20.elf; other 4-bit selector values choose amss.bin with phy_ucode.elf. Both use hes_w00_bdwlan.elf. An unobserved selector, failed cache lookup, empty/oversized input or missing member rejects the whole result without changing the output. There is no cross-revision fallback or fallback to the legacy renamed m3.bin slot. The MHI boot engine remains responsible for image format validation.

The addon cache and local injector accept the original filenames for both pairs, board data, regulatory data and optional trace configuration. Original binaries stay local and are not embedded in source. Existing GPU/touch/other addon records and the legacy staged path are preserved. The adapter has no runtime caller yet and cannot enable a radio.

ASan/UBSan host checks passed for all 16 selectors, the BAR field decoder, unavailable and malformed cache inputs at each bundle position, no alternative-pair lookup, and unchanged output on rejection. Five injector tests passed with synthetic data, including coexistence of both pairs and existing GPU/legacy entries. Real kernel compilation and hardware observation remain pending.
