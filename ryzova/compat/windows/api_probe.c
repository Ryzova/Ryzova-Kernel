/* SPDX-License-Identifier: GPL-3.0-only */
#include "api.h"
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <inttypes.h>
#ifdef CW_FILES_PROBE
#include "files_host.h"
#endif
#ifdef CW_TRACE_PROFILE
static int random_bytes(void *context,unsigned char *out,size_t n) {
    int fd=*(int *)context;size_t at=0;ssize_t got;
    while(at<n){got=read(fd,out+at,n-at);if(got<0 && errno==EINTR)continue;if(got<=0)return 0;at+=(size_t)got;}
    return 1;
}
#endif
static int utf16(const char *text,uint16_t *out,size_t cap) {
    size_t n=0;const unsigned char *p=(const unsigned char *)text;
    while(*p) {
        uint32_t c;unsigned int extra,i;
        if(*p<128){c=*p++;extra=0;}
        else if(*p>=0xc2 && *p<=0xdf){c=*p++&31;extra=1;}
        else if(*p>=0xe0 && *p<=0xef){c=*p++&15;extra=2;}
        else if(*p>=0xf0 && *p<=0xf4){c=*p++&7;extra=3;}
        else return 0;
        for(i=0;i<extra;i++){if((*p&0xc0)!=0x80)return 0;c=(c<<6)|(*p++&63);}
        if((extra==1 && c<128) || (extra==2 && c<2048) || (extra==3 && c<65536) || c>0x10ffff || (c>=0xd800 && c<=0xdfff))return 0;
        if(c>=65536){if(n+2>=cap)return 0;c-=65536;out[n++]=(uint16_t)(0xd800+(c>>10));out[n++]=(uint16_t)(0xdc00+(c&1023));}
        else {if(n+1>=cap)return 0;out[n++]=(uint16_t)c;}
    }
    out[n]=0;return 1;
}
static int number(const char *text,uint32_t max,uint32_t *out) {
    char *end;unsigned long n;errno=0;n=strtoul(text,&end,0);if(errno || !*text || *end || n>max)return 0;*out=(uint32_t)n;return 1;
}
static void hex(const unsigned char *bytes,uint32_t n) { uint32_t i;for(i=0;i<n;i++)printf("%02x",bytes[i]); }
int main(int argc,char **argv) {
    CwInput input;int fd,mode=CW_INPUT_PREFIX;unsigned char *arena=NULL,*heap=NULL;
    CwMachine m;CwPlan plan;CwLaunch launch;CwServices *s;uint32_t budget=CW_MAX_STEPS,profile=0,heap_limit;int status;
    unsigned int i;
#ifdef CW_TRACE_PROFILE
    int random_fd=-1;
#endif
#ifdef CW_FILES_PROBE
    CwFileNamespace *ns=NULL;CwFileHost *host=NULL;
#endif
    if(argc>=3 && !strcmp(argv[1],"-sections")){mode=CW_INPUT_SECTIONS;argc--;argv++;}
    if(argc<2 || argc>16 || argc==4)return 64;
    memset(&launch,0,sizeof(launch));
#ifdef CW_TRACE_PROFILE
    profile=CW_PROFILE_TRACE;
#endif
    launch.profile_flags=profile;
    heap_limit=CW_HEAP_LIMIT_FOR(profile);
    if(!utf16(argc>2?argv[2]:"flex.exe",launch.command_line,CW_COMMAND_UNITS))return 64;
    if(argc>4){if(!utf16(argv[3],launch.environment[0].name,64) || !utf16(argv[4],launch.environment[0].value,256))return 64;launch.environment_count=1;}
    if(argc>5 && !number(argv[5],3,&launch.console_mask))return 64;
    if(argc>6 && !number(argv[6],CW_LOW_API_MASK,&launch.api_mask))return 64;
    if(argc>7 && !number(argv[7],CW_STEP_LIMIT(profile),&budget))return 64;
#ifndef CW_FILES_PROBE
    if(argc>15)return 64;
    for(i=8;i<(unsigned int)argc;i++)if(!number(argv[i],cw_api_word_mask(i-7),&launch.api_mask_high[i-8]))return 64;
#else
    for(i=9;i<(unsigned int)argc;i++)if(!number(argv[i],cw_api_word_mask(i-8),&launch.api_mask_high[i-9]))return 64;
#endif
    fd=open(argv[1],O_RDONLY);if(fd<0)return 65;
    status=cw_read_image(fd,mode,&input);
    close(fd);
    if(status<0)return 65;
    if(status==CW_MEMORY)return 66;
    if(status)fprintf(stderr,"Windows PE input: %s\n",input.error);
    else status=cw_plan_input(&input,0,&plan,profile);
    if(status){printf("{\"status\":%d,\"executed\":false,\"allocation_bytes\":0}\n",status);free(input.bytes);return 1;}
    if(!cw_launch_allows_plan(&launch,&plan)){printf("{\"status\":10,\"executed\":false,\"allocation_bytes\":0}\n");free(input.bytes);return 1;}
    if((size_t)plan.image_bytes+CW_STACK+4096+heap_limit>CW_MAX_MEMORY){free(input.bytes);return 66;}
    arena=(unsigned char *)malloc((size_t)plan.image_bytes+CW_STACK);
    heap=(unsigned char *)malloc(heap_limit);s=(CwServices *)calloc(1,sizeof(*s));
    if(!arena || !heap || !s){free(arena);free(heap);free(s);free(input.bytes);return 66;}
    status=cw_load_input(&input,0,arena,(size_t)plan.image_bytes+CW_STACK,&m,profile);
    if(!status)status=cw_attach_services(&m,s,&launch,heap,heap_limit);
#ifdef CW_FILES_PROBE
    if(!status && argc>=9) {
        CwDirectoryGrant grant;int root;
        memset(&grant,0,sizeof(grant));strcpy(grant.ref,"work");grant.drive='C';grant.rights=31;
#ifdef CW_READONLY_ROOT
        grant.rights=9;
#endif
        ns=(CwFileNamespace *)calloc(1,sizeof(*ns));host=cw_file_host_new();
        root=open(argv[8],O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        if(!ns || !host || root<0 || cw_file_host_add_root(host,root)!=0)status=CW_API;
        if(root>=0)close(root);
        if(!status)status=cw_attach_files(&m,ns,&grant,1,cw_file_host_ops(),host);
    }
#endif
#ifdef CW_TRACE_PROFILE
    if(!status){random_fd=open("/dev/urandom",O_RDONLY|O_CLOEXEC);if(random_fd>=0){s->random_read=random_bytes;s->random_context=&random_fd;}}
#endif
    if(!status)status=cw_run(&m,budget);
#ifdef CW_TRACE_PROFILE
    if(random_fd>=0)close(random_fd);
#endif
    printf("{\"profile_flags\":%" PRIu32 ",\"unresolved_imports\":%" PRIu32 ",\"stop_import\":%" PRIu32 ",",profile,plan.unresolved_imports,m.stop_import);
    printf("\"status\":%d,\"executed\":%s,\"exited\":%s,\"exit_code\":%" PRIu32 ",\"exit_kind\":%" PRIu32 ",\"instructions\":%" PRIu32 ",\"imports\":%" PRIu32 ",\"diagnostic_version\":\"1",status,m.instructions?"true":"false",m.exited?"true":"false",m.exit_code,m.exit_kind,m.instructions,plan.import_count);
    printf("\",\"stop\":\"%s\",\"guest_ip\":%" PRIu64 ",\"stdout_hex\":\"",cw_status_name(status),m.last_guest_ip);
    if(m.services)hex(s->output[0],s->output_bytes[0]);
    printf("\",\"stderr_hex\":\"");
    if(m.services)hex(s->output[1],s->output_bytes[1]);
    printf("\",\"api_calls\":{");
    for(i=0;i<CW_API_COUNT;i++)printf("%s\"%s\":%" PRIu32,i?",":"",cw_api_name(i),m.services?s->calls[i]:0);
#ifdef CW_FILES_PROBE
    printf("},\"provider_open_files\":%" PRIu32 ",\"provider_read_bytes\":%" PRIu64
           ",\"provider_write_bytes\":%" PRIu64 ",\"native_kernel_qualified\":false}\n",
           host?cw_file_host_open_count(host):0,cw_file_host_read_bytes(host),cw_file_host_write_bytes(host));
    cw_files_close_all(&m);cw_file_host_destroy(host);free(ns);
#else
    printf("},\"native_kernel_qualified\":false}\n");
#endif
    free(s);free(heap);free(arena);free(input.bytes);return status?1:0;
}
