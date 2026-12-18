/* SPDX-License-Identifier: GPL-3.0-only */
/* A resident pixel editor for all three AMD64 Compact launchers. */
#include "ryzgui.h"

#define W 24
#define H 16
#define Ink 0xfff2f5ff
#define Hint 0xffacb6cc
#define Panel 0xff232b3c
#define Coral 0xffff876a
static unsigned words[1024];
static unsigned char art[W*H],before[W*H];
static const unsigned colors[]={
    0xff222641,0xff51438a,0xff977ac9,0xffee9fa2,
    0xffffd085,0xfff36d57,0xff528fc2,0xff7ee0cf
};
static int px=11,py=7,brush=7,grid=0,keyboard=0,undoable=0;

static void seed(void)
{
    int x,y,i;
    for(i=0;i<W*H;i++){
        x=i%W;y=i/W;
        art[i]=y<2?1:y<5?2:y<9?3:4;
        if((x-15)*(x-15)+(y-6)*(y-6)<12)art[i]=4;
        if(y>=10)art[i]=y<12?6:1;
        if(y>=10 && y<=14 && x>10+(y&1) && x<18-(y%3))art[i]=y%2?5:4;
        if(y>=4+(x>3?x-3:3-x) || y>=6+(x>20?x-20:20-x))art[i]=0;
        if(y>=8+(x>0?x:0) || y>=7+(23-x))art[i]=1;
        if(y==15 || y>=12+x || y>=12+23-x)art[i]=0;
        if((y==3 && x==7) || (y==1 && x==18) || (y==2 && x==21))art[i]=7;
    }
}
static void edit(int clear,int color)
{
    int i;
    if(!clear && art[py*W+px]==color)return;
    for(i=0;i<W*H;i++){
        before[i]=art[i];
        if(clear)art[i]=0;
    }
    if(!clear)art[py*W+px]=(unsigned char)color;
    undoable=1;
}
static void undo(void)
{
    int i;
    unsigned char v;
    if(!undoable)return;
    for(i=0;i<W*H;i++){v=before[i];before[i]=art[i];art[i]=v;}
}
static void draw(RzFrame *f)
{
    unsigned *pixels;
    int i,x,y;
    rz_begin(f,words,1024,384,240,0xff141a27);
    rz_box(f,0,0,384,34,0,Panel);
    rz_box(f,15,9,8,8,1,Coral);
    rz_box(f,24,9,8,8,1,0xffffd085);
    rz_box(f,15,18,8,8,1,0xff7ee0cf);
    rz_box(f,24,18,8,8,1,0xff977ac9);
    rz_text(f,42,11,2,Ink,"SKETCH");
    rz_text(f,126,14,1,Hint,"PIXEL EDITOR");
    rz_text(f,310,14,1,Ink,"24 X 16 PX");
    rz_box(f,12,44,248,168,4,0xff363f54);
    pixels=rz_pixels(f,16,48,W,H,10);
    if(!pixels)return;
    for(i=0;i<W*H;i++)pixels[i]=colors[art[i]];
    if(grid){
        for(i=1;i<W;i++)rz_line(f,16+10*i,48,16+10*i,207,0x40101931);
        for(i=1;i<H;i++)rz_line(f,16,48+10*i,255,48+10*i,0x40101931);
    }
    if(keyboard){
        x=16+px*10;y=48+py*10;
        rz_line(f,x,y,x+9,y,Ink);rz_line(f,x,y+9,x+9,y+9,Ink);
        rz_line(f,x,y,x,y+9,Ink);rz_line(f,x+9,y,x+9,y+9,Ink);
    }
    rz_text(f,275,48,1,Hint,"PALETTE");
    for(i=0;i<8;i++){
        x=275+24*(i%4);y=65+25*(i/4);
        if(i==brush)rz_box(f,x-2,y-2,24,24,5,Ink);
        rz_box(f,x,y,20,20,3,colors[i]);
    }
    rz_box(f,274,122,94,25,4,grid?0xff3d655f:Panel);
    rz_box(f,274,153,94,25,4,Panel);
    rz_box(f,274,184,94,25,4,Panel);
    rz_text(f,284,131,1,Ink,grid?"G  GRID ON":"G  GRID OFF");
    rz_text(f,284,162,1,undoable?Ink:Hint,"U  UNDO/REDO");
    rz_text(f,284,193,1,Coral,"C  CLEAR");
    rz_text(f,16,222,1,Hint,"1-8 COLOR    WASD MOVE    SPACE PAINT    Q QUIT");
}
int main(void)
{
    RzFrame f;
    unsigned ev;
    int x,y,key;
    seed();
    for(;;){
        draw(&f);
        if(f.error)return 2;
        ev=rz_present(&f);
        if(!ev)return 0;
        key=0;
        if(RZ_KIND(ev)==RzKey)key=RZ_KEY(ev);
        if(RZ_KIND(ev)==RzLeft || RZ_KIND(ev)==RzRight){
            keyboard=0;
            x=RZ_X(ev);y=RZ_Y(ev);
            if(x>=16 && x<256 && y>=48 && y<208){
                px=(x-16)/10;py=(y-48)/10;
                edit(0,RZ_KIND(ev)==RzRight?0:brush);
            }else if(x>=275 && x<371 && y>=65 && y<115 && (x-275)%24<20 && (y-65)%25<20)
                brush=(y-65)/25*4+(x-275)/24;
            else if(x>=274 && x<368){
                if(y>=122 && y<147)key='g';
                if(y>=153 && y<178)key='u';
                if(y>=184 && y<209)key='c';
            }
        }
        if(key=='q')return 0;
        if(key>='1' && key<='8')brush=key-'1';
        if(key=='g')grid=!grid;
        if(key=='c')edit(1,0);
        if(key=='u')undo();
        if(key==' ')edit(0,brush);
        if(key=='a' || key=='d' || key=='w' || key=='s'){
            keyboard=1;
            px=(px+W+(key=='d')-(key=='a'))%W;
            py=(py+H+(key=='s')-(key=='w'))%H;
        }
    }
}
