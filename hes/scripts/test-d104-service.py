"""Exercise the actual two launchd scripts with simulated sysctl responses."""
from pathlib import Path
import os, subprocess, tempfile

ram=os.getenv("HES_TEST_RAM_INPUT")
def script(role):
    if ram and role=="input":
        return (Path(ram).read_text().replace("target=8 ;","target=1 ;").replace("target=20 ;","target=2 ;")
                .replace("/usr/sbin/sysctl -n kern.osrelease","echo 26.0")
                .replace("/usr/sbin/sysctl -n hw.memsize","echo 4294967296")
                .replace("/usr/sbin/sysctl -n hw.ncpu","echo 8")
                .replace("/usr/sbin/sysctl -i ", "printf 'hw.activecpu: 6\\nkern.sched: edge\\n'; : ")
                .replace("/dev/disk", "/nonexistent/disk").replace("/dev/rdisk","/nonexistent/rdisk"))

    return Path(f'hes/scripts/d104-{role}.sh').read_text()

def test(response, expected):
    with tempfile.TemporaryDirectory() as tmp:
        server = (script('control')
                  .replace('/usr/sbin/sysctl -n "$key"', response)
                  .replace('/private/tmp', tmp)
                  .replace('/bin/sleep 1', '/bin/sleep 0.05'))
        client = (script('input').replace('/private/tmp', tmp)
                  .replace('msg=$(/sbin/mount_tmpfs', 'msg=$(true')
                  .replace('parent == 1 ', f'parent == {os.getpid()} ')
                  .replace('target=40', 'target=1').replace('target=90', 'target=2')
                  .replace('/bin/sleep 5', '/bin/sleep 0.1')
                  .replace('/bin/sleep 1', '/bin/sleep 0.1'))
        with subprocess.Popen(['/bin/bash','-c',server]) as proc:
            result = subprocess.run(['/bin/bash','-c',client],timeout=12,text=True,capture_output=True)
            assert proc.wait(timeout=4) == 0
            assert result.returncode == (expected != 3), result
            assert f'OK {expected} PID' in result.stdout, result
            if ram:
                assert "DARWIN 26.0 CPU 8 RAM 4096 MB" in result.stdout, result
                assert "D64 CPU hw.activecpu: 6" in result.stdout and "D64 CPU kern.sched: edge" in result.stdout, result
                assert "DEV BLOCK 0 RAW 0 FIRST NONE" in result.stdout, result
            if expected == 3:
                assert 'EARLY ST10 SF1 ND1 S7 F2' in result.stdout
                assert 'LATE ST10 SF1 ND1 S8 F24' in result.stdout
            print("D104 simulated replies:", expected, "OK")

test('echo ST10 SF1 ND1 S$((7+(n==3))) F$((n==3?24:2))', 3)
test('false', 0)
