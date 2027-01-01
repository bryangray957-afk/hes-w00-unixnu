"""Disable non-essential background launchd jobs in the disposable Data seed.

Borrowed from sheng/package/BootWatchdogPolicy.c: on a fresh, temporary Data
volume with no radios/accounts, coreduetd/PerfPowerServices/Siri/photo
analysis jobs burn CPU and page-in bandwidth during the boot and first app
loads. Write the same launchd policy files the kernel normally writes before
launchd starts, without touching desktop-critical services.
"""
from pathlib import Path
import hashlib, os, plistlib, runpy, tempfile

if not __debug__:
    raise SystemExit("requires assertions")
h = runpy.run_path(str(Path(__file__).with_name("prepare-od16.py")))
# Keep iconservices/WindowServer/loginwindow/Finder/Dock/audio/display and
# diagnostic services enabled. These are the offline bring-up CPU/IO hogs
# identified by sheng and present in this 26C5035r SystemOS.
DISABLED = (
    "com.apple.coreduetd",
    "com.apple.PerfPowerServices",
    "com.apple.PerfPowerServicesExtended",
    "com.apple.perfpowermetricd",
    "com.apple.ReportMemoryException",
    "com.apple.modelcatalogd",
    "com.apple.siriinferenced",
    "com.apple.siriknowledged",
    "com.apple.siriactionsd",
    "com.apple.duetexpertd",
    "com.apple.photoanalysisd",
    "com.apple.mediaanalysisd",
    "com.apple.mediastream.mstreamd",
    "com.apple.identityservicesd",
    "com.apple.locationd",
    "com.apple.CommCenter",
    "com.apple.findmy.findmybeaconingd",
    "com.apple.icloud.searchpartyd",
    "com.apple.ndoagent",
    "com.apple.biomesyncd",
    "com.apple.email.maild",
    "com.apple.amsengagementd",
    "com.apple.adid",
    "com.apple.financed",
    "com.apple.softwareupdateservicesd",
    "com.apple.eyereliefd",
    "com.apple.fairplayd.A2",
    "com.apple.passd",
    "com.apple.cameracaptured",
    "com.apple.fairplayd",
    "com.apple.mobile.obliteration",
)
def generate(source, target, policy, *, extra_files=None, daily_files=None):
    assert hashlib.sha256(source.read_bytes()).hexdigest() == source.with_suffix(".sha256").read_text().strip()
    assert not target.exists() and not target.with_suffix(".sha256").exists()

    policy_dir = Path("private/var/db/com.apple.xpc.launchd")
    plist_rel = policy_dir / "disabled.plist"
    marker_rel = policy_dir / "disabled.migrated"
    opts = ["-imagekey", "diskimage-class=CRawDiskImage", "-owners"]

    with tempfile.TemporaryDirectory(dir=source.parent) as tmp:
        raw = Path(tmp) / "copy.raw"
        h["expand"](source, raw)
        ids = {}
        with h["mount"](raw, opts + ["off"]) as m:
            def track(p, mode):
                assert p.resolve() == p and p.is_relative_to(m)
                p.chmod(mode)
                st = p.stat()
                ids[st.st_ino] = (p.name, p.parent.stat().st_ino, st.st_mode)

            cur = m
            for part in policy_dir.parts:
                cur = cur / part
                if cur.exists():
                    assert cur.is_dir()
                else:
                    cur.mkdir()
                    track(cur, 0o755)
            assert (m / plist_rel).resolve() == m / plist_rel
            assert not (m / plist_rel).exists() and not (m / marker_rel).exists()
            with (m / plist_rel).open("xb") as stream:
                plistlib.dump(policy, stream, fmt=plistlib.FMT_XML, sort_keys=True)
            with (m / marker_rel).open("xb") as stream:
                stream.write(b"")
            for rel in (plist_rel, marker_rel):
                p = m / rel
                p.chmod(0o644)
                st = p.stat()
                ids[st.st_ino] = (p.name, p.parent.stat().st_ino, st.st_mode)
            home = set()
            if daily_files:
                import hes_daily
                hes_daily.install(m,track,daily_files)
            if extra_files:
                for rel, data in extra_files.items():
                    p = m / rel
                    assert p.resolve() == p and p.is_relative_to(m) and p.parent.is_dir()
                    desktop_commands = {
                        Path("Users/hes/Desktop/重启到 Fastboot.command"): "guest-fastboot.command",
                        Path("Users/hes/Desktop/UFS 只读测速.command"): "guest-ufs-read.command",
                    }
                    if rel in desktop_commands:
                        assert data == Path(__file__).with_name(desktop_commands[rel]).read_bytes()
                        with p.open("xb") as stream:
                            stream.write(data)
                        track(p, 0o700)
                        home.add(p.stat().st_ino)
                        continue
                    if rel == Path("Users/hes/Library/Preferences/com.apple.dock.plist"):
                        assert p.is_file() and p.stat().st_nlink == 1
                        p.unlink()
                    with p.open("xb") as stream:
                        plistlib.dump(data, stream, fmt=plistlib.FMT_BINARY)
                    user = rel.is_relative_to("Users/hes/Library/Preferences")
                    track(p, 0o600 if user else 0o644)
                    if user:
                        home.add(p.stat().st_ino)
        h["owners"](raw, ids, home)
        candidate = Path(tmp) / "bootjobs.dbr"
        h["d"].pack(raw, candidate)
        check = Path(tmp) / "verify.raw"
        h["expand"](candidate, check)
        with h["mount"](check, opts + ["on", "-readonly"]) as m:
            read = plistlib.loads((m / plist_rel).read_bytes())
            assert read == policy and len(read) == len(policy)
            assert (m / marker_rel).read_bytes() == b""
            for rel in (plist_rel, marker_rel):
                st = (m / rel).stat()
                assert (st.st_uid, st.st_gid, st.st_mode & 0o777) == (0, 0, 0o644), (rel, st)
            dir_st = (m / policy_dir).stat()
            assert (dir_st.st_uid, dir_st.st_gid, dir_st.st_mode & 0o777) == (0, 0, 0o755)
        digest = hashlib.sha256(candidate.read_bytes()).hexdigest()
        os.link(candidate, target)
        target.with_suffix(".sha256").write_text(digest + "\n")
        print(f"Verified launchd disabled policy for {len(policy)} background jobs")


if __name__ == "__main__":
    source = h["out"].with_name("data-hes-quiet.dbr")
    target = source.with_name("data-hes-bootjobs.dbr")
    policy = {label: True for label in DISABLED}
    generate(source, target, policy)
