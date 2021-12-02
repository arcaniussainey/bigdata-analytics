#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sketch.h"

/*
    For an example of using the sketches I'm looking at records in the
    following format (could convert log files to this format):

        service event
        ssh     connect
        ssh     disconnect
        web     error

    We can have a sketch of events and another of services. For now
    just return counts for the events we know we're interested in.
    A sketch doesn't actually give us the keys that were put in it.
*/
int main(int argc,char** argv){
    CountMin* cm = cm_new(1024,5);
    HLL* h = hll_new(10);
    if (!cm || !h){if(cm){cm_free(cm);} if(h){hll_free(h);} return 1;}
    char line[256],service[64],event[64],extra;
    size_t bad = 0;
    while (fgets(line,sizeof(line),stdin)){
        if (!strchr(line,'\n') && !feof(stdin)){
            int ch; while ((ch=getchar())!='\n' && ch!=EOF){}
            bad++; continue;
        }
        if (sscanf(line,"%63s %63s %c",service,event,&extra)!=2){bad++; continue;}
        hll_add(h,string_key(service));
        cm_add(cm,string_key(event),1);
    }
    printf("events: %llu  distinct services: %.0f  invalid records: %zu\n",(unsigned long long)cm->total,hll_estimate(h),bad);
    for (int i=1; i<argc; i++){
        printf("%s: %u\n",argv[i],cm_estimate(cm,string_key(argv[i])));
    }
    cm_free(cm); hll_free(h);
    return 0;
}
