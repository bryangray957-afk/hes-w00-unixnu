"""Build and execute HES Edge's production scheduling decisions with fake psets."""
from pathlib import Path
import shutil,subprocess,tempfile

root=Path(__file__).resolve().parents[2]
patches=root/'hes/patches/xnu'
file='osfmk/kern/sched_clutch.c'
with tempfile.TemporaryDirectory() as d:
    tmp=Path(d)
    (tmp/file).parent.mkdir(parents=True)
    shutil.copyfile(root/'xnu'/file,tmp/file)
    for name in ['hes-edge','hes-edge-input']:
        subprocess.run(['patch','-s','-p1'],cwd=tmp,input=(patches/(name+'.patch')).read_bytes(),check=True)
    source=(tmp/file).read_text()
    def part(begin,end):
        a=source.index(begin)
        return source[a:source.index(end,a)]
    core=part('uint64_t hes_edge_input_until;', '/*\n * Edge Scheduler Steal Silo Support')
    migration=part('/* Do not immediately send an interactive thread','uint32_t dst_load =')
    matrix=part('static inline sched_clutch_edge\nhes_edge_balanced(', '/*\n * sched_edge_cpu_init_completed')
    (tmp/'edge.inc').write_text(core+matrix+'''
bool normal_spill(thread_t thread,processor_set_t preferred_pset,processor_set_t dst_pset,bool shared_rsrc_thread){
    int preferred_pset_type=preferred_pset->pset_type;
'''+migration+'''
    return true;
}
''')
    subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror','-O2',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I'+str(tmp),str(root/'hes/tests/edge-input.cpp'),'-o',str(tmp/'probe')],check=True)
    subprocess.run([tmp/'probe'],check=True)
