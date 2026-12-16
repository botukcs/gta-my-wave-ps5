"""Check VI-Patch folder installation, MP3 handoff, metadata and user files."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / 'test.c').write_text(r'''
#include <assert.h>
#include "wave_vi.c"
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
static int valid=1;
int wave_source_valid(void){return valid;}
const char *wave_source_audio(void){return "input.mp3";}
static void logline(const char *text){
    FILE *f=fopen(LOG_FILE,"a"); assert(f);
    fprintf(f,"[20.100] %s\n",text); fclose(f);
}
static void check_audio(void){
    drmp3 mp;
    assert(drmp3_init_file(&mp,SLOT,NULL));
    assert(mp.sampleRate==48000 && mp.channels==2);
    float samples[2048];
    assert(drmp3_read_pcm_frames_f32(&mp,1024,samples)==1024);
    drmp3_uninit(&mp);
}
static int ticks, fetched, announced, finished;
int game_alive(void){
    if (++ticks>3) return 0;
    logline(PLAY "48000 Hz, 2 ch) at 0 s, level 1.0");
    return 1;
}
void wave_log(int level,const char *fmt,...) {}
void wave_vi_status(const char *title){
    if(title) { assert(!strcmp(title,"Artist — Track")); announced++; }
}
void wave_finished(int skipped){ finished++; }
int wave_next(char *title,unsigned size,int (*pump)(void),int *cmd){
    unsigned char buf[512];
    FILE *f=fopen(SLOT,"rb");
    assert(f && fread(buf,1,512,f)==512 && !memmem(buf,512,"TPE1",4));
    fclose(f);
    if (++fetched==3) { *cmd=1; return 0; }
    snprintf(title,size,"Artist — Track");
    logline(PLAY "48000 Hz, 2 ch) at 0 s, level 1.0");
    return 1;
}
int main(void){
    assert(!mkdir(VI_ROOT,0700));
    assert(wave_vi_detect()==0);
    logline("inject: music through the game's own radio (wave player), no TV service");
    assert(!mkdir(FOLDER,0700));
    assert(!wave_vi_detect() && access(SLOT,F_OK));
    assert(!rmdir(FOLDER));
    assert(wave_vi_detect()==2 && owned());
    check_audio();
    assert(!access(FOLDER "/cover.png",F_OK));
    FILE *label=fopen(FOLDER "/station.txt","r");
    char line[64]; assert(label && fgets(line,sizeof line,label));
    assert(!strcmp(line,"Моя волна\n")); fclose(label);
    assert(!unlink(LOG_FILE));
    logline("folder 1 \"My Wave\" (shown \"My Wave\", cover yes): 1 songs");
    logline("inject: music through the game's own radio (wave player), no TV service");
    assert(wave_vi_detect()==1);
    FILE *log=fopen(LOG_FILE,"r"); assert(log && !opened(log));
    logline(PLAY "48000 Hz, 2 ch) at 0 s, level 1.0");
    assert(opened(log)==1 && !opened(log));
    logline("playing another.mp3 (44100 Hz, 2 ch)");
    assert(opened(log)==-1);
    fclose(log);
    assert(!link(SLOT,"input.mp3"));
    FILE *old=fopen(SLOT,"rb"); assert(old);
    assert(publish("Певец — Трек",0));
    check_audio();
    unsigned char buf[512];
    assert(fread(buf,1,512,old)==512 && !memmem(buf,512,"TPE1",4));
    fclose(old);
    FILE *next=fopen(SLOT,"rb");
    assert(next && fread(buf,1,512,next)==512 && memmem(buf,512,"TPE1",4));
    assert(memmem(buf,512,"Трек",strlen("Трек"))); fclose(next);
    valid=0;
    assert(!publish("Wrong account",0));
    assert(publish(NULL,0));
    valid=1;
    assert(!wave_vi_run() && announced==2 && finished==2 && fetched==3);
    check_audio();
    assert(!unlink(SLOT));
    assert(!symlink("../../input.mp3",SLOT));
    assert(!publish(NULL,0) && !wave_vi_detect());
    return 0;
}
''', encoding='utf8')
    subprocess.run(['cc','-D_GNU_SOURCE','-ffunction-sections','-Wl,--gc-sections',
                    '-fsanitize=address,undefined','-no-pie','-DVI_ROOT="radio"',
                    '-I',root/'src/player','-I',root/'src/third_party',
                    'test.c','-lm','-o','test'],cwd=work,check=True)
    subprocess.run(['./test'],cwd=work,check=True,timeout=10)
    if __import__('os').environ.get('WAVE_BUILD_SEED') == '1':
        from zipfile import ZipFile, ZIP_DEFLATED
        with ZipFile(root/'release/my-wave-vi-station.zip','w',ZIP_DEFLATED) as z:
            z.write(work/'input.mp3','My Wave/My Wave.mp3')
            z.write(work/'radio/My Wave/station.txt','My Wave/station.txt')
            z.write(work/'radio/My Wave/cover.png','My Wave/cover.png')
    print('PASS: VI-Patch folder, decoder, log events, ID3, open file continuity, account and ownership')
