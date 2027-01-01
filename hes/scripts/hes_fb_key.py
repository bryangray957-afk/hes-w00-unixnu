"""Private HES USB pairing shared by the desktop build and its local client."""
import os
from pathlib import Path
import secrets
import stat

KEY = Path(__file__).resolve().parents[2] / "private/hes16/usb-fastboot.key"

def pairing(create=False, path=KEY):
    if create:
        try:
            fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600)
        except FileExistsError:
            pass
        else:
            with os.fdopen(fd, "wb") as f:
                f.write(secrets.token_bytes(32))
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as f:
        st = os.fstat(f.fileno())
        if (not stat.S_ISREG(st.st_mode) or st.st_uid != os.getuid() or
                stat.S_IMODE(st.st_mode) != 0o600 or st.st_nlink != 1):
            raise ValueError("USB pairing requires an owner-only regular key file")
        data = f.read(33)
    if len(data) != 32 or data == bytes(32):
        raise ValueError("Missing or invalid HES USB pairing")
    return data
