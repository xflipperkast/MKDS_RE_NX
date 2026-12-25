"""Run the actual voice lookup and mixer against every driver and event."""
from pathlib import Path
import tempfile, subprocess, sys
platform = Path(__file__).resolve().parents[1] / "port/platform"
source = (platform / "sound.c").read_text()
mixer = source[source.index("#if PORT_SWITCH_PLAYER == 1\n"):source.index("\n#endif\n\nvoid port_snd_render")]
test = """
#include <stdio.h>
#include <assert.h>
#include <math.h>
#define PORT_SWITCH_PLAYER 1
#define snd_lock()
#define hapi_mutex_unlock(x)
static int s_master_volume = 127;
""" + mixer + """
int main(void) {
    for (unsigned d=0; d<18; ++d) {
        for (unsigned e=0; e<16; ++e) {
            assert(port_roster_voice(d,e)==((d>=2 && d<=9) || d>=12));
            if (d<2 || d==10 || d==11) continue;
            assert(currentVoice.start+currentVoice.length<=sizeof(voicePCM)-1);
            assert(currentVoice.length>100 && currentVoice.length<=48000);
            double energy=0;
            for (unsigned n=0; n<currentVoice.length*3+2; ++n) {
                float sample=roster_sample(48000);
                assert(fabs(sample)<=10400);
                energy+=sample*sample;
            }
            assert(energy>1e6 && roster_sample(48000)==0);
        }
    }
    assert(!port_roster_voice(18,0) && !port_roster_voice(2,16));
    assert(port_roster_voice(3,14));
    s_master_volume=0;
    for (int i=0;i<10000;i++) assert(!roster_sample(44100));
    fwrite(voicePCM,1,sizeof(voicePCM)-1,stdout);
}
"""
with tempfile.TemporaryDirectory() as d:
    exe = Path(d)/"voices"
    subprocess.run(["cc","-O2","-I",platform,"-x","c","-","-o",exe],input=test,text=True,check=True)
    data = subprocess.check_output([exe])
    if len(sys.argv)>1:
        assert Path(sys.argv[1]).read_bytes().count(data)==1
print("Voice lookup, playback, silence, volume and defaults passed",len(data),"bytes")
