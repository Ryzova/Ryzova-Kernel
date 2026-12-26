/* SPDX-License-Identifier: GPL-3.0-only */
#include "api.h"
#include "files.h"
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <signal.h>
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
static int number(const char *text,uint32_t max,uint32_t *out) {
    char *end;unsigned long n;errno=0;n=strtoul(text,&end,0);if(errno || !*text || *end || n>max)return 0;*out=(uint32_t)n;return 1;
}
static void hex(const unsigned char *bytes,uint32_t n) { uint32_t i;for(i=0;i<n;i++)printf("%02x",bytes[i]); }
int main(int argc,char **argv) {
    CwInput input;int fd,mode=CW_INPUT_PREFIX,capture=0,console=0,records=0;unsigned char *arena=NULL,*heap=NULL;
    CwMachine m;CwPlan plan;CwLaunch launch;CwServices *s;uint32_t budget=CW_MAX_STEPS,profile=0,heap_limit;int status;
    unsigned int i;
    uint32_t stream=0,batch=0,slices=0,pool=0;
    CwInputFile inputs[CW_INPUT_FILES];
    uint32_t input_count=0;
    int bindings;
#ifdef CW_TRACE_PROFILE
    int random_fd=-1;
#endif
#ifdef CW_FILES_PROBE
    CwFileNamespace *ns=NULL;CwFileHost *host=NULL;
#endif
    while(argc>=3) {
        if(!strcmp(argv[1],"-stdin"))capture=1;
        else if(!strcmp(argv[1],"-input-file")){
            if(argc<5 || input_count==CW_INPUT_FILES)return 64;
            inputs[input_count].name=argv[2];
            inputs[input_count++].source=argv[3];
            argc-=2;argv+=2;
        }
        else if(!strcmp(argv[1],"-large-records")){
            if(records)return 64;
            records=1;
        }
        else if(!strcmp(argv[1],"-console")){
            if(console)return 64;
            console=1;
        }
        else if(!strcmp(argv[1],"-crt-pool")){
            if(pool || !(pool=cw_stream_limit(argv[2])) || pool>CW_CRT_POOL_MAX_MIB)return 64;
            pool*=CW_CRT_POOL_UNIT;
            argc--;argv++;
        }
        else if(!strcmp(argv[1],"-slices")){
            if(slices || !(slices=cw_stream_limit(argv[2])) || slices>CW_MAX_SLICES)return 64;
            argc--;argv++;
        }
        else if(!strcmp(argv[1],"-batch")){
            if(batch || !(batch=cw_stream_limit(argv[2])))return 64;
            argc--;argv++;
        }
        else if(!strcmp(argv[1],"-stream")){
            if(stream || !(stream=cw_stream_limit(argv[2])))return 64;
            argc--;argv++;
        }
        else if(!strcmp(argv[1],"-sections"))mode=CW_INPUT_SECTIONS;
        else break;
        argc--;argv++;
    }
    if(input_count && (!stream || batch))return 64;
    if(argc==2 && !strcmp(argv[1],"-input-file"))return 64;
    if(argc<2 || argc>16 || argc==4 || (stream && capture))return 64;
    if((console && (!stream || batch)) || (argc==2 && !strcmp(argv[1],"-console")))return 64;
    if((batch && slices) || ((batch || slices) && !stream))return 64;
    if(argc==2 && (!strcmp(argv[1],"-large-records") || !strcmp(argv[1],"-batch") || !strcmp(argv[1],"-slices") || !strcmp(argv[1],"-crt-pool")))return 64;
#ifdef CW_FILES_PROBE
    if((batch || slices || pool || console || records || input_count) && argc>=9)return 64;
#endif
    bindings=(console?CW_BIND_CONSOLE:0)|(input_count?CW_BIND_INPUT_FILES:0);
    if(stream && signal(SIGPIPE,SIG_IGN)==SIG_ERR)return 65;
    memset(&launch,0,sizeof(launch));
#ifdef CW_TRACE_PROFILE
    profile=CW_PROFILE_TRACE;
#endif
    launch.profile_flags=profile;
    if(records){
        if(!stream || batch || slices || pool || profile!=CW_PROFILE_TRACE)
            return 64;
        pool=cw_record_pool_bytes(stream);
        slices=CW_RECORD_SLICES;
    }
    if(pool && (!stream || batch || profile!=CW_PROFILE_TRACE))return 64;
    heap_limit=CW_HEAP_LIMIT_FOR(profile);
    if(!cw_launch_text(argc>2?argv[2]:"flex.exe",launch.command_line,CW_COMMAND_UNITS))return 64;
    if(argc>4){if(!cw_launch_text(argv[3],launch.environment[0].name,64) || !cw_launch_text(argv[4],launch.environment[0].value,256))return 64;launch.environment_count=1;}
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
    else status=cw_plan_app(&input,0,&plan,profile,bindings);
    if(!status && !cw_launch_allows_plan(&launch,&plan))status=CW_API;
    if(status && stream){fprintf(stderr,"Windows admission: %s\n",cw_status_name(status));free(input.bytes);return 1;}
    if(status){printf("{\"status\":%d,\"executed\":false,\"allocation_bytes\":0}\n",status);free(input.bytes);return 1;}
    if((size_t)plan.image_bytes+CW_STACK+4096+heap_limit+pool+input_count*CW_FILE_LIMIT>CW_MAX_MEMORY){free(input.bytes);return 66;}
    arena=(unsigned char *)malloc((size_t)plan.image_bytes+CW_STACK);
    heap=(unsigned char *)malloc(heap_limit);s=(CwServices *)calloc(1,sizeof(*s));
    if(!arena || !heap || !s){free(arena);free(heap);free(s);free(input.bytes);return 66;}
    status=cw_load_app(&input,0,arena,(size_t)plan.image_bytes+CW_STACK,&m,profile,bindings);
    if(!status)status=cw_attach_services(&m,s,&launch,heap,heap_limit);
    if(!status && (capture || stream)) {
        const char *error=stream?cw_stream_stdio(&m,stream):cw_capture_stdin(&m,0);
        if(error){
            fprintf(stderr,"Windows input: %s\n",error);
            free(s);free(heap);free(arena);free(input.bytes);return 65;
        }
    }
    if(!status && console)s->standard_input->console=1;
    if(!status && pool)status=records?cw_crt_record_open(&m):cw_crt_pool_open(&m,pool);
    if(!status && input_count){
        const char *error=cw_attach_inputs(&m,inputs,input_count);
        if(error){
            fprintf(stderr,"Windows input: %s\n",error);
            if(pool)cw_crt_pool_close(s);
            free(s->standard_input);free(s);free(heap);free(arena);free(input.bytes);
            return 65;
        }
    }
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
    if(!status){
        if(slices)status=cw_run_slices(&m,budget,slices);
        else if(batch)status=cw_run_batches(&m,&input,&launch,budget,batch);
        else status=cw_run(&m,budget);
    }
#ifdef CW_TRACE_PROFILE
    if(random_fd>=0)close(random_fd);
#endif
    if(input_count)cw_release_inputs(&m);
    if(pool)cw_crt_pool_close(s);
    if(stream){
        int code=0;
        if(s->standard_input && s->standard_input->fault){
            fprintf(stderr,"Windows input/output: %s\n",s->standard_input->fault);
            code=74;
        }else if(slices && status==CW_BUDGET){
            fprintf(stderr,"Windows stopped: instruction-budget after %" PRIu32 " steps\n",m.instructions);
            code=1;
        }else if(status || !m.exited){
            fprintf(stderr,"Windows stopped: %s\n",cw_status_name(status));
            code=1;
        }else code=m.exit_code>255?1:(int)m.exit_code;
#ifdef CW_FILES_PROBE
        cw_files_close_all(&m);cw_file_host_destroy(host);free(ns);
#endif
        free(s->standard_input);free(s);free(heap);free(arena);free(input.bytes);
        return code;
    }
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
    free(s->standard_input);free(s);free(heap);free(arena);free(input.bytes);return status?1:0;
}
