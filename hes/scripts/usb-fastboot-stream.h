// One authenticated transaction on the already pinned HES vendor interface.
// First read the device proof. Only a verified host proceeds with its tag.
// Commands have no automatic retry, even on a lost final status packet.
static int fastboot_transfer(IOUSBDeviceInterface500 **dev, unsigned op, const unsigned char *part) {
    unsigned char reply[96] = {0};
    IOUSBDevRequestTO req = {0};
    req.bmRequestType = 0xc0;
    req.bRequest = op;
    req.wValue = part[0] | (part[1] << 8);
    req.wIndex = part[2] | (part[3] << 8);
    req.wLength = sizeof reply;
    req.pData = reply;
    req.noDataTimeout = 2500;
    req.completionTimeout = 3000;
    IOReturn result = (*dev)->DeviceRequestTO(dev, &req);
    if (result || req.wLenDone != sizeof reply || memcmp(reply,"HFB1",4) ||
        reply[4] != op || reply[5]) {
        fprintf(stderr, "HES USB Fastboot rejected or incomplete at %02x (%08x)\n", op, result);
        return 4;
    }
    if (op == 0x70 || op == 0x79) {
        if (fwrite(reply,1,sizeof reply,stdout) != sizeof reply || fflush(stdout)) return 5;
    }
    return 0;
}

static int fastboot_exchange(IOUSBDeviceInterface500 **dev) {
    static const unsigned char magic[4] = {'H','F','B','1'};
    unsigned char tag[32];
    int rc = fastboot_transfer(dev,0x70,magic);
    if (rc) return rc;
    size_t n = fread(tag,1,sizeof tag,stdin);
    if (!n && feof(stdin)) return 0; // authenticated probe only
    if (n != sizeof tag || fgetc(stdin) != EOF || ferror(stdin)) return 5;
    for (unsigned i=0; i<8; ++i) {
        rc = fastboot_transfer(dev,0x71+i,tag+i*4);
        if (rc) return rc;
    }
    return fastboot_transfer(dev,0x79,magic);
}
