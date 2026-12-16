/* VI-Patch 1.9.5 folder backend. The player opens the file before logging
 * "playing <path> ...". Rename publishes the next song without touching that fd. */
#include "wave.h"
#include "wave_log.h"
#include "game.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
#include "radio_icon_png.h"

#ifndef VI_ROOT
#define VI_ROOT "/data/vi-patch/radio"
#endif
#define FOLDER VI_ROOT "/My Wave"
#define SLOT FOLDER "/My Wave.mp3"
#define LOG_FILE VI_ROOT "/radio.log"
#define SIGNATURE "GTA-My-Wave-slot-v1"
#define TMP FOLDER "/.wave-new"
#define PLAY "playing " SLOT " ("

static int regular(const char *path) {
    struct stat s;
    return !lstat(path, &s) && S_ISREG(s.st_mode);
}
static int owned(void) {
    struct stat s;
    if (lstat(FOLDER, &s) || !S_ISDIR(s.st_mode) || !regular(SLOT)) return 0;
    FILE *f = fopen(SLOT, "rb");
    if (!f) return 0;
    char tag[sizeof SIGNATURE];
    int ok = !fseek(f, 20, SEEK_SET) && fread(tag,1,sizeof tag,f)==sizeof tag &&
             !memcmp(tag,SIGNATURE,sizeof tag);
    fclose(f);
    return ok;
}

static void ss(unsigned char *dst, unsigned n) {
    for (int i=3;i>=0;i--) { dst[i]=n&127; n>>=7; }
}
static size_t id3_text(unsigned char *p, const char *key, const char *s, size_t n) {
    memcpy(p,key,4);
    ss(p+4,n+1);
    p[10]=3;
    memcpy(p+11,s,n);
    return n+11;
}
static int write_song(FILE *out, FILE *in, const char *title) {
    unsigned char tag[512]={ 'I','D','3',4 };
    ss(tag+6,sizeof tag-10);
    memcpy(tag+10,"PRIV",4);
    ss(tag+14,sizeof SIGNATURE);
    memcpy(tag+20,SIGNATURE,sizeof SIGNATURE);
    size_t off=20+sizeof SIGNATURE;
    if (strlen(title)>255) return 0;
    const char *split=strstr(title," — ");
    if (split) {
        off+=id3_text(tag+off,"TPE1",title,split-title);
        title=split+strlen(" — ");
    }
    id3_text(tag+off,"TIT2",title,strlen(title));
    if (fwrite(tag,1,sizeof tag,out)!=sizeof tag) return 0;
    if (!in) {
        /* 96 silent MPEG-1 Layer III frames, stereo, 48 kHz, 128 kbit/s. */
        unsigned char frame[384]={0xff,0xfb,0x94,0};
        for (int i=0;i<96;i++)
            if (fwrite(frame,1,sizeof frame,out)!=sizeof frame) return 0;
        return 1;
    }
    unsigned char head[10];
    if (fread(head,1,10,in)!=10) return 0;
    long pos=0;
    if (!memcmp(head,"ID3",3)) {
        for (int i=6;i<10;i++) {
            if (head[i]&128) return 0;
            pos=128*pos+head[i];
        }
        pos+=10+(head[3]==4 && (head[5]&16) ? 10 : 0);
    }
    if (fseek(in,pos,SEEK_SET)) return 0;
    unsigned char buf[16384];
    size_t n, total=0;
    while ((n=fread(buf,1,sizeof buf,in))) {
        if (!total && (n<4 || buf[0]!=255 || (buf[1]&0xe0)!=0xe0)) return 0;
        if (fwrite(buf,1,n,out)!=n) return 0;
        total+=n;
    }
    return total>=384 && !ferror(in);
}

static int publish(const char *title, int initial) {
    if (!initial && !owned()) return 0;
    FILE *input=title ? fopen(wave_source_audio(),"rb") : NULL;
    if (title && !input) return 0;
    int fd=open(TMP,O_CREAT|O_EXCL|O_WRONLY,0600);
    FILE *out=fd>=0 ? fdopen(fd,"wb") : NULL;
    int ok=out && write_song(out,input,title ? title : "My Wave");
    if (out) { if (fclose(out)) ok=0; }
    else if (fd>=0) close(fd);
    if (input) fclose(input);
    if (ok && (!title || wave_source_valid()) &&
        (initial ? (access(SLOT,F_OK) && errno==ENOENT) : owned()) &&
        !rename(TMP,SLOT)) return 1;
    if (fd>=0) unlink(TMP);
    return 0;
}

static void station_label(void) {
    static const char name[] = "Моя волна\n";
    int fd=open(FOLDER "/station.txt", O_CREAT|O_EXCL|O_WRONLY,0600);
    if (fd<0) return;
    ssize_t n=write(fd,name,sizeof name-1);
    close(fd);
    if (n!=(ssize_t)sizeof name-1) unlink(FOLDER "/station.txt");
}

/* Return 0 for HTTP, 1 for an indexed slot, 2 after first installation. */
int wave_vi_detect(void) {
    if (!access(FOLDER "/live.txt", F_OK)) return 0;
    struct stat root;
    if (lstat(VI_ROOT,&root) || !S_ISDIR(root.st_mode)) return 0;
    if (!regular(LOG_FILE) || !access(VI_ROOT "/tv.txt",F_OK)) return 0;
    FILE *f=fopen(LOG_FILE,"r");
    if (!f) return 0;
    int native=0, indexed=0;
    char line[1024];
    for (int i=0;i<512 && fgets(line,sizeof line,f);i++) {
        if (strstr(line,"] inject: music through the game's own radio")) native=1;
        if (strstr(line,"] folder ") && strstr(line," \"My Wave\" (shown ")) indexed=1;
        if (native) break;
    }
    fclose(f);
    if (!native) return 0;
    if (owned()) { station_label(); return indexed ? 1 : 2; }
    if (mkdir(FOLDER,0700)) return 0; /* Never adopt an existing user folder. */
    if (!publish(NULL,1)) { rmdir(FOLDER); return 0; }
    station_label();
    int fd=open(FOLDER "/cover.png",O_CREAT|O_EXCL|O_WRONLY,0600);
    if (fd>=0) {
        ssize_t n=write(fd,radio_icon_png,RADIO_ICON_PNG_SIZE);
        close(fd);
        if (n!=RADIO_ICON_PNG_SIZE) unlink(FOLDER "/cover.png");
    }
    return 2;
}

static int opened(FILE *log) {
    char line[1024];
    int event=0;
    clearerr(log);
    for (int i=0;i<256;i++) {
        long offset=ftell(log);
        if (!fgets(line,sizeof line,log)) break;
        if (!strchr(line,'\n') && feof(log)) { fseek(log,offset,SEEK_SET); break; }
        char *s=strstr(line,"] playing ");
        if (s) event=!strncmp(s+2,PLAY,sizeof PLAY-1) ? 1 : -1;
    }
    return event;
}

static int stopped(void) {
    static unsigned calls;
    return !(++calls%50) && !game_alive();
}
int wave_vi_run(void) {
    FILE *log=fopen(LOG_FILE,"r");
    if (!log) return 1;
    if (fseek(log,0,SEEK_END) || !publish(NULL,0)) { fclose(log); return 1; }
    wave_log(WL_INFO,"VI-Patch folder ready, waiting for My Wave");
    int pending=0, selected=0, error=0;
    char title[256];
    wave_vi_status(NULL);
    while (game_alive()) {
        int event=opened(log);
        if (event) selected=event>0;
        if (event<0) wave_vi_status(NULL);
        if (pending && !wave_source_valid()) {
            wave_vi_status(NULL);
            wave_finished(1);
            pending=0;
            if (!publish(NULL,0)) { error=1; break; }
        }
        if (event==1 && pending) {
            wave_log(WL_INFO,"VI-Patch opened prepared song");
            wave_vi_status(title);
            wave_finished(0);
            pending=0;
            /* The open descriptor keeps playing. A failed next download must
               never replay the previous account's music. */
            if (!publish(NULL,0)) { error=1; break; }
        }
        if (selected && !pending) {
            int command=0;
            if (wave_next(title,sizeof title,stopped,&command)) {
                /* Drain placeholder reopens while the network was busy. */
                int during=opened(log);
                if (during) selected=during>0;
                if (during<0) wave_vi_status(NULL);
                if (!publish(title,0)) {
                    int invalidated=!wave_source_valid();
                    wave_finished(1);
                    if (invalidated) continue;
                    error=1;
                    break;
                }
                pending=1;
                wave_log(WL_INFO,"VI-Patch next song ready");
            } else if (command) break;
            else { sleep(2); continue; }
        }
        usleep(300000);
    }
    if (pending) wave_finished(1);
    wave_vi_status(NULL);
    if (!publish(NULL,0)) error=1;
    if (error) wave_log(WL_ERROR,"VI-Patch slot update failed errno=%d",errno);
    fclose(log);
    return error;
}
