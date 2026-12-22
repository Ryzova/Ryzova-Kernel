/* SPDX-License-Identifier: GPL-3.0-only */
/* Only for the single-threaded, explicitly linked terminal profile.
 * Handles are local capabilities for preloaded guest code. A close drops
 * one reference, never an executable mapping or a dependency edge. */
enum { DlHandle = 0x1f000, DlMessage = 3584 };

static int
dyld_service(const Mac8Image *plan, Mac14Link *link, const unsigned char *arena,
             const unsigned char *stack, const char *name, Word a0, Word a1, Word *result)
{
    Mac14Object *o;
    unsigned int i;
    int len;
    const char *key;
    char symbol[Mac14Name];
    Word address;
    if(!strcmp(name,"__dyld_image_count")){
        *result=link->count+1;
        return 1;
    }
    if(!strcmp(name,"__dyld_get_image_header") || !strcmp(name,"__dyld_get_image_vmaddr_slide") ||
       !strcmp(name,"__dyld_get_image_name")){
        i=(unsigned int)a0;
        if(i>link->count)return 1;
        o=&link->object[i];
        address=MAC8_BASE+o->base;
        if(!strcmp(name,"__dyld_get_image_header"))*result=address;
        else if(!strcmp(name,"__dyld_get_image_name"))*result=i?address+o->id:StackBase+Args;
        else *result=address-o->preferred;
        return 1;
    }
    if(!strcmp(name,"_dlerror")){
        if(link->error)*result=SERVICE_BASE+DlMessage;
        link->error=0;
        return 1;
    }
    if(!strcmp(name,"_dlopen")){
        len=string_length(plan,arena,stack,a0,Mac14Name);
        if(len<0 || !(key=(const char *)guest_read(plan,arena,stack,a0,len+1,1)))return -1;
        /* RTLD_NOW with optional LOCAL or NOLOAD. No filesystem search. */
        if(((unsigned int)a1&~20U)==2){
            for(i=1;i<=link->count;i++){
                o=&link->object[i];
                if(!strcmp(key,(const char *)o->file.bytes+o->id)){
                    o->references++;
                    *result=DlHandle+16*i;
                    return 1;
                }
            }
        }
        link->error=1;
        return 1;
    }
    if(strcmp(name,"_dlclose") && strcmp(name,"_dlsym"))return 0;
    for(i=1;i<=link->count;i++){
        o=&link->object[i];
        if(a0!=DlHandle+16*i || !o->references)continue;
        if(!strcmp(name,"_dlclose")){
            o->references--;
            return 1;
        }
        len=string_length(plan,arena,stack,a1,Mac14Name-1);
        if(len<0 || !(key=(const char *)guest_read(plan,arena,stack,a1,len+1,1)))return -1;
        symbol[0]='_';
        memmove(symbol+1,key,len+1);
        *result=mac14_lookup(o,symbol);
        if(*result)return 1;
        break;
    }
    link->error=1;
    if(!strcmp(name,"_dlclose"))*result=~(Word)0;
    return 1;
}
