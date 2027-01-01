"""Run Sheng's host tests on HES, then actually exercise the mixer and period path."""
import os,sys,subprocess
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parents[1]
daily=root/'hes/daily'
shared=root/'sheng/package'
sys.path.insert(0,str(daily))
import audio
temp=Path(sys.argv[1]).resolve(strict=True)
os.environ['HES_DAILY_WORK']=str(temp)
os.environ.pop('CCC_OVERRIDE_OPTIONS',None)
def run(*args):
    subprocess.run(args,check=True)
run(sys.executable,'-B',daily/'hal.py')
test=(shared/'tests/audio_hal_host.c').read_text()
assert test.count('objs[2] == kInVolume')==1 and test.count('written == 5 * sizeof(AudioObjectID)')==1
test=test.replace('../../hal/ShengAudioPlugIn.c','HesAudioPlugIn.c')
test=test.replace('written == 3 * sizeof(AudioObjectID) && objs[0] == kVolume && objs[1] == kMute && objs[2] == kInVolume',
    'written == 2 * sizeof(AudioObjectID) && objs[0] == kVolume && objs[1] == kMute')
test=test.replace('written == 5 * sizeof(AudioObjectID)','written == 3 * sizeof(AudioObjectID)')
# Plugin never opens IOService for this test. Its shared page is simulated.
test=test[:test.index('    puts("PASS actual HAL')]+(here/'mix.inc').read_text()+'}\n'
(temp/'hal-test.c').write_text(test)
generated=audio.compose(temp)
callbacks=generated[generated.index('#include "HesAudioEvent.inc"'):generated.index('bool gprSend(')]
callbacks+=generated[generated.index('extern "C" int sheng_audio_request('):generated.index('extern "C" bool hes_audio_register(')]
(temp/'audio-callbacks.inc').write_text(callbacks)
(temp/'period-constants.inc').write_text(generated[generated.index('constexpr uint32_t kDmaBytes'):generated.index('struct Region {')])
(temp/'period.inc').write_text(generated[generated.index('bool submitPeriod('):generated.index('void startOutput(')])
(temp/'reach.c').write_text(audio.reach())
flags=['-O1','-g','-fno-omit-frame-pointer','-fsanitize=address,undefined','-fno-sanitize-recover=all',
       '-I',temp,'-I',shared,'-I',root/'sheng/hal','-I',daily]
objects=[]
run('xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror',*flags,
    here/'audio-event.cpp','-o',temp/'test-audio-event')
run(temp/'test-audio-event')
for item in (temp/'hal-test.c',temp/'reach.c',shared/'ShengGpr.c'):
    objects.append(temp/(item.stem+'.o'))
    run('xcrun','clang',*flags,'-c',item,'-o',objects[-1])
run('xcrun','clang++','-std=c++17',*flags,here/'audio-reply.cpp',*objects[1:],'-o',temp/'test-replies')
run(temp/'test-replies')
speaker=(daily/'HesSpeaker.inc').read_text()
(temp/'speaker-setup.inc').write_text(speaker[speaker.index('#include "HesCodecVotes.h"'):])
run('xcrun','clang++','-std=c++17',*flags,here/'audio-route.cpp',*objects[1:],'-o',temp/'test-route')
run(temp/'test-route')
run('xcrun','clang++','-std=c++17',*flags,here/'output.cpp',*objects,'-framework','CoreFoundation','-framework','IOKit','-o',temp/'test-mix')
run(temp/'test-mix')

from microphone_hal import source as input_source
(temp/'HesMicrophone.c').write_text(input_source())
run('xcrun','clang','-Wall','-Wextra','-Werror',*flags,here/'mic-hal.c',
    '-framework','CoreFoundation','-framework','IOKit','-o',temp/'test-input-hal')
run(temp/'test-input-hal')
run('xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror',*flags,
    here/'mic-queue.cpp','-o',temp/'test-input-queue')
run(temp/'test-input-queue')

import display_audio
display_audio.board()
(temp/'HesDisplayAudio.c').write_text(display_audio.source())
run('xcrun','clang','-Wall','-Wextra','-Werror',*flags,here/'dpa-hal.c',
    '-framework','CoreFoundation','-framework','IOKit','-o',temp/'test-dpa-hal')
run(temp/'test-dpa-hal')

worker=(daily/'HesDpaWorker.inc').read_text()
(temp/'dpa-session.inc').write_text(worker[:worker.index('static void dpaWorker(')])
run('xcrun','clang++','-std=c++17',*flags,here/'dpa-graph.cpp',*objects[1:],'-o',temp/'test-dpa-graph')
run(temp/'test-dpa-graph')
