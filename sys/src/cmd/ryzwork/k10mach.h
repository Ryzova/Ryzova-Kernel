/* SPDX-License-Identifier: GPL-3.0-only */
/* M15 command walk. Count declarations only. Never follow install names,
 * process chained fixups, verify signatures, or schedule initializers. */
#ifndef RYZ_K10MACH_H
#define RYZ_K10MACH_H
#include "k10read.h"
#include "k10types.h"

static int
k10machwalk(K10Input *in, ryz_m15_report_t *out)
{
    K10Word lo[RYZ_M15_MAX_SEGMENTS],hi[RYZ_M15_MAX_SEGMENTS];
    K10Word off,end,va,span,file,raw,first,last,at,size,entry,entrylo,entryhi;
    unsigned i,j,n,cmd,width,sections,maxprot,prot,index,ntext,zero;
    unsigned char b[80],name[RYZ_M15_MAX_NAME_LEN];

    if(!k10get(in,0,b,32) || k10u32(b)!=RYZ_MH_MAGIC_64)return RYZ_M15_ERR_BAD_MAGIC;
    out->cputype=k10u32(b+4);
    if(out->cputype==RYZ_CPU_TYPE_X86_64)out->page_size=4096;
    else if(out->cputype==RYZ_CPU_TYPE_ARM64)out->page_size=16384;
    else return RYZ_M15_ERR_BAD_ARCH;
    out->ncmds=k10u32(b+16);
    off=32;
    end=off+k10u32(b+20);
    if(k10u32(b+12)!=2 || !out->ncmds || out->ncmds>4096 ||
       end>in->size || end-off<8*out->ncmds || end-off>16*1024*1024)
        return RYZ_M15_ERR_BAD_CMD;

    first=~(K10Word)0;
    last=entry=entrylo=entryhi=0;
    ntext=0;
    for(i=0;i<out->ncmds;i++){
        if(end-off<8 || !k10get(in,off,b,8))return RYZ_M15_ERR_BAD_CMD;
        cmd=k10u32(b);
        width=k10u32(b+4);
        if(width<8 || width%8 || width>end-off)return RYZ_M15_ERR_BAD_CMD;
        if(cmd==RYZ_LC_SEGMENT_64){
            index=out->segment_count;
            if(index>=RYZ_M15_MAX_SEGMENTS)return RYZ_M15_ERR_LIMIT;
            if(width<72 || !k10get(in,off,b,72))return RYZ_M15_ERR_BAD_CMD;
            va=k10u64(b+24);
            span=k10u64(b+32);
            file=k10u64(b+40);
            raw=k10u64(b+48);
            maxprot=k10u32(b+56);
            prot=k10u32(b+60);
            sections=k10u32(b+64);
            if((maxprot&6)==6 || (prot&6)==6)return RYZ_M15_ERR_WX_SEGMENT;
            if(va%out->page_size || span%out->page_size)return RYZ_M15_ERR_BAD_ALIGNMENT;
            if((prot&~maxprot) || (maxprot&~7U) || !span || raw>span ||
               file>in->size || raw>in->size-file || sections>4096-out->section_count ||
               width!=72+80*sections)return RYZ_M15_ERR_BAD_CMD;
            if(span>~(K10Word)0-va)return RYZ_M15_ERR_IMAGE_TOO_LARGE;
            for(j=0;j<index;j++)
                if(va<hi[j] && lo[j]<va+span)return RYZ_M15_ERR_SEGMENT_OVERLAP;
            lo[index]=va;
            hi[index]=va+span;
            out->segment_count++;
            zero=!memcmp(b+8,"__PAGEZERO",11);
            if(zero){
                if(index || va || raw || prot || maxprot || sections)return RYZ_M15_ERR_BAD_CMD;
            }else{
                if(va<first)first=va;
                if(va+span>last)last=va+span;
            }
            if((prot&RYZ_VM_PROT_EXECUTE) && !memcmp(b+8,"__TEXT",7)){
                if(ntext++ || file || raw<end)return RYZ_M15_ERR_BAD_CMD;
                entrylo=end;
                entryhi=raw;
            }
            for(j=0;j<sections;j++){
                if(!k10get(in,off+72+80*j,b,80))return RYZ_M15_ERR_BAD_CMD;
                at=k10u64(b+32);
                size=k10u64(b+40);
                if(at<va || size>span || at-va>span-size)return RYZ_M15_ERR_BAD_CMD;
                n=k10u32(b+64)&255;
                if(n!=1 && n!=12 && n!=18 && size &&
                   (at-va>raw || size>raw-(at-va) || k10u32(b+48)!=file+(at-va)))
                    return RYZ_M15_ERR_BAD_CMD;
                out->section_count++;
                if(!memcmp(b,"__objc_classlist",16)){
                    if(size%8 || size/8>0xffffffffU-out->objc_classes)return RYZ_M15_ERR_LIMIT;
                    out->objc_classes+=(unsigned)(size/8);
                }else if(!memcmp(b,"__objc_methname",16))out->has_objc_methname=1;
                else if(!memcmp(b,"__mod_init_func",16)){
                    if(size%8 || size/8>0xffffffffU-out->mod_init_funcs)return RYZ_M15_ERR_LIMIT;
                    out->mod_init_funcs+=(unsigned)(size/8);
                }else if(!memcmp(b,"__thread_vars",14))out->has_tls=1;
            }
        }else if(cmd==RYZ_LC_LOAD_DYLIB || cmd==RYZ_LC_LOAD_WEAK_DYLIB || cmd==RYZ_LC_REEXPORT_DYLIB){
            if(width<24 || out->dylib_total>=RYZ_M15_MAX_DYLIBS ||
               !k10get(in,off,b,24))return RYZ_M15_ERR_BAD_DYLIB;
            n=k10u32(b+8);
            if(n<24 || n>=width)return RYZ_M15_ERR_BAD_DYLIB;
            j=width-n;
            if(j>sizeof name)j=sizeof name;
            if(!k10get(in,off+n,name,j) || !name[0] || !memchr(name,0,j))
                return RYZ_M15_ERR_BAD_DYLIB;
            if(cmd==RYZ_LC_LOAD_DYLIB)out->dylib_strong++;
            else if(cmd==RYZ_LC_LOAD_WEAK_DYLIB)out->dylib_weak++;
            else out->dylib_reexport++;
            out->dylib_total++;
        }else if(cmd==RYZ_LC_DYLD_CHAINED_FIX || cmd==RYZ_LC_CODE_SIGNATURE){
            if(width!=16 || !k10get(in,off,b,16))return RYZ_M15_ERR_BAD_LINKEDIT;
            at=k10u32(b+8);
            size=k10u32(b+12);
            if(!size || at<end || at>in->size || size>in->size-at)return RYZ_M15_ERR_BAD_LINKEDIT;
            if(cmd==RYZ_LC_DYLD_CHAINED_FIX){
                if(out->has_chained_fixups)return RYZ_M15_ERR_BAD_LINKEDIT;
                out->has_chained_fixups=1;
            }else{
                if(out->has_code_sig_envelope)return RYZ_M15_ERR_BAD_LINKEDIT;
                out->has_code_sig_envelope=1;
            }
        }else if(cmd==RYZ_LC_MAIN){
            if(width!=24 || out->has_main || !k10get(in,off,b,24))return RYZ_M15_ERR_BAD_CMD;
            entry=k10u64(b+8);
            out->has_main=1;
        }
        off+=width;
    }
    if(off!=end || !ntext || first>=last || (out->has_main && (entry<entrylo || entry>=entryhi)))
        return RYZ_M15_ERR_BAD_CMD;
    out->virtual_span=last-first;
    if(out->virtual_span>RYZ_M15_MAX_VIRTUAL_IMAGE)return RYZ_M15_ERR_IMAGE_TOO_LARGE;
    return RYZ_M15_OK;
}

static int
k10mach(K10Input *in, ryz_m15_report_t *out)
{
    memset(out,0,sizeof *out);
    out->file_size=in->size;
    out->status=k10machwalk(in,out);
    out->metadata_bytes_read=in->bytes;
    return out->status;
}
#endif
