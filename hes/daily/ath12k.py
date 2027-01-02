"""Build Sheng's WCN7850 driver with the HES XNU target. All generated
trees stay in one caller-owned scratch directory, outside the checkout."""
from pathlib import Path
import hashlib,json,os,subprocess,sys

root=Path(__file__).resolve().parents[2]
src=root/'sheng/drivers/Ath12kWifi'
builder=root/'sheng/scripts/build-ath12k-wifi.py'
pin=subprocess.check_output(['git','-C',src,'rev-parse','HEAD'],text=True).strip()
def prepare(work):
    module=work/'wifi'
    if not module.exists():
        module.mkdir()
        archive=subprocess.Popen(['git','-C',src,'archive',pin],stdout=subprocess.PIPE)
        subprocess.run(['tar','-xf','-','-C',module],stdin=archive.stdout,check=True)
        assert not archive.wait()
    # Reuse the local M6 source cache without letting prepare.sh modify it.
    # An APFS clone shares unchanged blocks. Only the freshly archived
    # resolver is executed, and it checks every pinned revision offline.
    cached=False
    if os.getenv('HES_REUSE_M6')=='1' and not (module/'deps').exists():
        lock=(module/'tools/source-lock.json').read_bytes()
        for base in sorted((root/'private').glob('.m6-check.*/work')):
            identity=base/'ath/source.commit'
            old=base/'wifi/tools/source-lock.json'
            deps=base/'wifi/deps'
            if not (identity.is_file() and old.is_file() and deps.is_dir() and
                    deps.resolve()==deps and old.read_bytes()==lock):
                continue
            # The driver can advance independently of Linux, FreeBSD and
            # wpa_supplicant. Reuse only the dependencies of an identical
            # tracked lock. The driver and resolver always come from pin.
            prior=identity.read_text().strip()
            if len(prior)!=40 or any(c not in '0123456789abcdef' for c in prior):
                continue
            tracked=subprocess.run(['git','-C',src,'show',prior+':tools/source-lock.json'],
                                   stdout=subprocess.PIPE,stderr=subprocess.DEVNULL)
            if tracked.returncode or tracked.stdout!=lock:
                continue
            subprocess.run(['/bin/cp','-cR',deps,module/'deps'],check=True)
            cached=True
            break
    # The GitHub stable mirror allows a partial clone. Keep the upstream lock
    # unchanged and require the same commit before fetching the sparse paths.
    linux=module/'deps/linux'
    if not linux.exists():
        lock=json.loads((module/'tools/source-lock.json').read_text())['linux']
        linux.parent.mkdir(exist_ok=True)
        subprocess.run(['git','clone','--depth','1','--branch',lock['ref'],'--filter=blob:none','--sparse',
                        'https://github.com/gregkh/linux.git',linux],check=True)
    code=builder.read_text()
    assert code.count('from kernel_target import TRIPLE')==1
    code=code.replace('from kernel_target import TRIPLE',"TRIPLE='arm64e-apple-ios27.0'")
    resolver="[sys.executable, str(module / 'tools/fetch-sources.py')"
    code=code.replace("['bash', str(module / 'tools/fetch-sources.sh')]",resolver+(", '--check']" if cached else "]"))
    if os.getenv('HES_LLVM_BIN'):
        code=code.replace(
            "llvm = Path(subprocess.run(['brew', '--prefix', 'llvm'], check=True, capture_output=True, text=True).stdout.strip()) / 'bin'",
            f"llvm = Path({os.environ['HES_LLVM_BIN']!r})")
    sys.argv=[str(builder),str(module),str(work/'ath')]
    exec(compile(code,str(builder),'exec'),dict(__file__=str(builder),__name__='__main__'))
    (work/'ath/source.commit').write_text(pin+'\n')

if __name__=='__main__':
    prepare(Path(sys.argv[1]).resolve(strict=True))
