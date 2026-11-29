#ifndef JGR_PORTABLE_SKATER_LIGHT_H
#define JGR_PORTABLE_SKATER_LIGHT_H
#include "skater_light_bank.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Source coordinates of the sector tables passed to 0c3828 and 0c3ac4.
   Stages with a null table keep the arguments from their constructor. */
typedef int (*SkaterLightRead)(void *,unsigned,void *,unsigned);
static int skater_constructor_normal(SkaterLightRead read,void *source,int final,float normal[8])
{
    static const unsigned shibuya[]={0,0,0,0x8c02f910,0x8c02f914,0x8c02f910,0x8c02f90c,0x8c02f904};
    static const unsigned groove[]={0x8c0e50e0,0x8c0e50dc,0,0x8c0e50d8,0x8c0e50d4,0x8c0e50d0,0x8c0e50cc,0x8c0e50c4};
    const unsigned *fields=final?groove:shibuya;
    for(unsigned i=0;i<8;i++){
        normal[i]=1.f; /* FLDI1 */
        if(fields[i] && read(source,fields[i],normal+i,4))return -1;
    }
    return 0;
}
static int skater_final_cel(SkaterLightRead read,void *source,SkaterLightRow *row)
{
    static const unsigned directions[]={0x8c0e50d0,0x8c0e50f8,0x8c0e50f0};
    /* R comes from MOV #imm,R7 and G from MOV #imm,R0. B and the next
       two channels are 32-bit literals. The final B is MOV #imm,R0. */
    static const unsigned fields[]={0x8c0e4f78,0x8c0e4f8c,0x8c0e50ec,0x8c0e50e8,0x8c0e50e4,0x8c0e4f7c};
    for(unsigned i=0;i<6;i++)
        if(read(source,fields[i],&row->colors[i/3][i%3],i==0 || i==1 || i==5 ? 1:4))return -1;
    for(unsigned i=0;i<3;i++)if(read(source,directions[i],row->direction+i,4))return -1;
    return 0;
}
static int skater_light_extract(SkaterLightRead read,void *source,FILE *out)
{
    static const unsigned tables[][2]={{0,0x8c175164},{0x8c17c580,0x8c17d3c0},{0x8c175d90,0x8c176350},
        {0,0},{0x8c1fbd34,0x8c1fc614},{0x8c2018a4,0x8c2022c4}};
    SkaterLightIndex index={{'S','K','L','1'},0,{0}};
    SkaterLightRow *rows=calloc(SKATER_LIGHT_LIMIT,sizeof *rows);
    if(!rows)return -1;
    int result=-1;
    for(unsigned st=0;st<6;st++){
        unsigned sectors=skater_sector_base[st+1]-skater_sector_base[st];
        for(unsigned s=0;s<sectors;s++){
            SkaterLightRow row={0};
            if(tables[st][0]){
                if(read(source,tables[st][0]+32*s,row.normal,32))goto done;
            }else if(skater_constructor_normal(read,source,st==3,row.normal))goto done;
            if(tables[st][1]){
                if(read(source,tables[st][1]+36*s,row.colors,24) ||
                   read(source,tables[st][1]+36*s+24,row.direction,12))goto done;
            }else if(skater_final_cel(read,source,&row))goto done;
            if(!skater_light_valid(&row))goto done;
            unsigned i=0;
            while(i<index.count && memcmp(rows+i,&row,sizeof row))i++;
            if(i==index.count){
                if(i==SKATER_LIGHT_LIMIT)goto done;
                rows[index.count++]=row;
            }
            index.sector[skater_sector_base[st]+s]=i;
        }
    }
    result=fwrite(&index,sizeof index,1,out)==1 && fwrite(rows,sizeof *rows,index.count,out)==index.count ? 0:-1;
done:
    free(rows);
    return result;
}
#ifdef JGR_SKATER_LIGHT_CLI
static int skater_exe_read(void *file,unsigned address,void *out,unsigned bytes)
{
    return fseek(file,address-0x8c010000u,SEEK_SET) || fread(out,1,bytes,file)!=bytes;
}
int main(int argc,char **argv)
{
    if(argc!=3)return 2;
    FILE *exe=fopen(argv[1],"rb"),*out=fopen(argv[2],"wb");
    int result=!exe || !out || skater_light_extract(skater_exe_read,exe,out);
    if(exe)fclose(exe);
    if(out && fclose(out))result=1;
    return result;
}
#endif
#endif
