/* SPDX-License-Identifier: GPL-3.0-only */
/* Private to a Compact launcher started by ryzgui. No arbitrary fd or path
 * comes from the app. A single request is outstanding at any time. */
#ifndef RYZ_DISPLAY_H
#define RYZ_DISPLAY_H
static int
ryzdisplay(const unsigned char *packet, unsigned int n)
{
    unsigned int reply,step;
    static int closed;
    long written;

    if(closed || n<16 || n>65536 || write(3,&n,4)!=4)return -1;
    while(n){
        step=n>4096?4096:n;
        written=write(3,packet,step);
        if(written<=0)return -1;
        packet+=written;
        n-=written;
    }
    if(readn(3,&reply,4)!=4 || reply>0x07ffffff)return -1;
    if(!reply)closed=1;
    return reply;
}
#endif
