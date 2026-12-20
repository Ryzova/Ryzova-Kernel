/* SPDX-License-Identifier: GPL-3.0-only */
/* Check that the shared single-step entry point retains its contract. */
#include "runtime.h"
#include <stdio.h>
#include <string.h>

int main(int argc,char **argv) {
    static CwMachine m,original;
    static unsigned char file[1024],arena[8192+CW_STACK];
    FILE *fp;
    if(argc!=2 || !(fp=fopen(argv[1],"rb")))return 1;
    if(fread(file,1,sizeof(file),fp)!=sizeof(file))return 2;
    fclose(fp);
    if(cw_load(file,sizeof(file),0,arena,sizeof(arena),&m))return 3;
    if(cw_cpu_step(&m)!=CW_OK || m.r[0]!=m.ip+3)return 4;
    memcpy(&original,&m,sizeof(m));
    if(cw_cpu_step(&m)!=CW_OPCODE || memcmp(&original,&m,sizeof(m)))return 5;
    if(cw_run(&m,3)!=CW_OK || !m.exited || m.exit_code!=37)return 6;
    return 0;
}
