/* run68 parent with a mock RCD block. Also used as the RCP.X child. */
#include <x68k/dos.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static volatile unsigned char *rcd;
static volatile unsigned trace;

static void init(void) { trace = trace*10 + (rcd[12]==1 ? 1 : 9); }
static void begin(void) { trace = trace*10 + 2; }
static void stop(void) { trace = trace*10 + 3; }

int main(int argc, char **argv)
{
    if (argc < 2) return 8;
    if (argv[1][0]=='-') {
        printf("panel %s\n",argv[1]);
        return 0;
    }
    unsigned char *b = _dos_malloc(65536);
    if ((int)b < 0) return 8;
    b += 240; /* MCB + 0x100 */
    rcd = b;
    memset(b,0,256);
    memcpy(b,"RCD 3.00\x12\x34\x56\x78",12);
    *(void **)(b+16) = b+256;
    *(unsigned *)(b+242) = 64000;
    typedef void (*Routine)(void);
    char option = argc>2 ? argv[2][0] : 0;
    if (option=='S') *(unsigned *)(b+242) = 1024;
    if (option=='H' || (option>='0' && option<='9')) {
        unsigned available = (unsigned)_dos_malloc(0xffffff) & 0xffffff;
        unsigned leave = (option=='H' ? 80 : atoi(argv[2]))*1024;
        if (available <= leave || (int)_dos_malloc(available-leave)<0) return 8;
    }
    if (option!='I') *(Routine *)(b+32) = init;
    if (option!='B') *(Routine *)(b+40) = begin;
    *(Routine *)(b+44) = stop;
    *(unsigned *)(b+64) = option=='A';
    struct dos_comline cmd = {0};
    if (argv[1][0]=='R') {
        FILE *f = fopen("XMAS88.MID","rb");
        if (!f) return 8;
        *(unsigned *)(b+106) = fread(b+256,1,64000,f);
        fclose(f);
        strcpy(cmd.buffer,"-R");
    } else {
        const char *name = "XMAS88.MID";
        if (option=='Q') name = "\"X  MAS.MID\"";
        if (option=='W') name = "X  MAS.MID";
        if (option=='E') name = "XMAS88";
        if (option=='H') name = "LARGE.MID";
        if (option=='D') name = "ABSENT.MID";
        if (option=='F') {
            FILE *f = fopen("FULL","r");
            if (!f || !fgets(cmd.buffer,sizeof(cmd.buffer),f)) return 8;
            fclose(f);
        } else sprintf(cmd.buffer,"-%s %s",argv[1],name);
    }
    cmd.len = strlen(cmd.buffer);
    /* Poison all unused bytes, including the original NUL. */
    if (strchr("CLZT",option) && option) {
        memset(cmd.buffer+cmd.len,'!',sizeof(cmd.buffer)-cmd.len);
        if (option!='T') {
            cmd.buffer[cmd.len] = option=='C' ? '\r' : option=='L' ? '\n' : 0;
            cmd.len += 2;
        }
    }
    int rc;
    if (option=='M') {
        /* DRIVER.s CALL_PLAYER: contiguous locals, inherited environment. */
        struct { char name[256]; struct dos_comline tail; } frame;
        _Static_assert(sizeof(frame)==512, "CALL_PLAYER frame");
        memset(&frame,0xa5,sizeof(frame));
        memcpy(frame.name,"ItoR -bn XMAS88.MID\0",sizeof("ItoR -bn XMAS88.MID\0"));
        int search = _dos_pathchk(frame.name,&frame.tail,NULL);
        rc = search < 0 ? search : _dos_loadexec(frame.name,&frame.tail,NULL);
        printf("mode2=%d name=%.255s len=%u tail=%.*s mode0=%d\n",
               search,frame.name,frame.tail.len,frame.tail.len,frame.tail.buffer,rc);
    } else rc = _dos_loadexec("ITOR.X",&cmd,NULL);
    printf("rc=%d valid=%d trace=%u\n",rc,rcd[12],trace);
    return rc;
}
