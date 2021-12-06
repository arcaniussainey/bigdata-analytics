#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "sketch.h"

/*
    Instead of keeping the sketch of ALL events we can keep a sketch
    for a minute, print out what we want from it, and reuse it.
    This assumes our timestamps are in order. We could keep several
    intervals around if we wanted to handle events arriving late.

    seconds service event
    0       ssh     connect
    20      ssh     disconnect
    61      web     error
*/
void print_events(uint64_t minute,CountMin* cm,HLL* h,int argc,char** argv){
    printf("minute %llu: events=%llu services~%.0f\n",(unsigned long long)minute,(unsigned long long)cm->total,hll_estimate(h));
    for (int i=1; i<argc; i++){
        printf("  %s: %u\n",argv[i],cm_estimate(cm,string_key(argv[i])));
    }
}

int main(int argc,char** argv){
    CountMin* cm = cm_new(1024,5);
    HLL* h = hll_new(10);
    if (!cm || !h){if(cm){cm_free(cm);} if(h){hll_free(h);} return 1;}
    char line[256];
    size_t bad = 0;
    uint64_t minute = 0,prev = 0;
    int started = 0;
    while (fgets(line,sizeof(line),stdin)){
        if (!strchr(line,'\n') && !feof(stdin)){
            int ch; while ((ch=getchar())!='\n' && ch!=EOF){}
            bad++; continue;
        }
        char* ts = strtok(line," \t\r\n");
        char* service = strtok(NULL," \t\r\n");
        char* event = strtok(NULL," \t\r\n");
        if (!ts || !service || !event || strtok(NULL," \t\r\n")){bad++; continue;}
        char* end;
        errno = 0;
        uint64_t sec = strtoull(ts,&end,10);
        if (*ts<'0' || *ts>'9' || *end || errno || (started && sec<prev)){bad++; continue;}
        if (started && sec/60 != minute){
            print_events(minute,cm,h,argc,argv);
            memset(cm->table,0,cm->width*cm->depth*sizeof(uint32_t));
            cm->total = 0;
            memset(h->regs,0,h->m);
        }
        minute = sec/60;
        prev = sec;
        started = 1;
        cm_add(cm,string_key(event),1);
        hll_add(h,string_key(service));
    }
    if (started){print_events(minute,cm,h,argc,argv);}
    printf("invalid records: %zu\n",bad);
    cm_free(cm); hll_free(h);
    return ferror(stdin)?1:0;
}
